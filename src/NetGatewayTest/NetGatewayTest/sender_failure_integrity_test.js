'use strict';

// Execute the real sender scenario and owned fixtures; inject only a failed test log write.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { performance } = require('node:perf_hooks');

async function main() {
    const options = Object.fromEntries(process.argv.slice(2).map(value => {
        const match = /^--(module|server|report)=(.+)$/.exec(value);
        assert.ok(match, 'Expected --module, --server and --report');
        return [match[1], match[2]];
    }));
    assert.equal(process.argv.length, 5);
    assert.ok(['module', 'server', 'report'].every(name => path.isAbsolute(options[name] || '')));
    assert.ok(!fs.existsSync(options.report), 'Use a fresh report');
    const directory = path.dirname(options.report);
    fs.mkdirSync(directory, { recursive: true });
    const children = [];
    const injected = new Error('controlled sender-service log write failure');
    const originalWrite = fs.writeFileSync;
    const launcher = require('./local_link_gateway_process_test');
    let writes = 0;
    let caught = null;
    let timer;
    const unhandled = [];
    const onUnhandled = error => unhandled.push(error);
    process.on('unhandledRejection', onUnhandled);
    fs.writeFileSync = function(filename, ...args) {
        if (path.resolve(String(filename)) === path.join(directory, 'sender-service.json')) {
            ++writes;
            throw injected;
        }
        return originalWrite.call(fs, filename, ...args);
    };
    const requireObserved = name => {
        if (name !== './local_link_gateway_process_test') return require(name);
        return Object.assign({}, launcher, { start(...args) {
            const child = launcher.start(...args);
            children.push(child);
            if (args[2] !== 'sender-service') return child;
            const ready = child.ready.then(async match => {
                originalWrite.call(fs, path.join(directory, 'service.stop'), 'stop');
                await child.completed.catch(() => {});
                return match;
            });
            ready.catch(() => {});
            return Object.assign({}, child, { ready });
        } });
    };
    const filename = path.join(__dirname, 'run_wasm_test.js');
    const text = fs.readFileSync(filename, 'utf8');
    const end = text.lastIndexOf('process.exitCode = 125; main()');
    assert.ok(end > 0);
    const context = { require: requireObserved, module: { exports: {} }, __dirname, __filename: filename,
        process, console, Buffer, Uint8Array, setTimeout, clearTimeout, performance, AggregateError };
    try {
        const subject = vm.runInNewContext(text.slice(0, end) + '\n;({ run: senderDelivery, replyMatches: senderReplyMatches });', context, { filename });
        const run = subject.run;
        const body = new Uint8Array([0, 7, 255]);
        assert.ok(subject.replyMatches({ status: 0, bytes: body.slice() }, body));
        for (const status of [1, 2, 3, 4, -9]) {
            assert.equal(subject.replyMatches({ status, bytes: body.slice() }, body), false, 'Same body cannot disguise an unsuccessful result');
        }
        for (const reply of [null, { status: 0 }, { status: 0, bytes: new Uint8Array([0, 8, 255]) },
            { status: 0, bytes: new Uint8Array([0, 7]) }]) {
            assert.equal(subject.replyMatches(reply, body), false, 'Missing or wrong bytes cannot be accepted');
        }
        const deadline = new Promise((resolve, reject) => {
            timer = setTimeout(() => reject(new Error('Sender failure integrity deadline')), 20000);
        });
        try { await Promise.race([run(options.module, options.server, path.join(directory, 'scenario.json')), deadline]); }
        catch (error) { caught = error; }
        await new Promise(resolve => setImmediate(resolve));
        assert.equal(caught, injected, 'Keep the first real child log failure');
        assert.equal(writes, 1);
        assert.equal(children.length, 2);
        assert.ok(children.every(child => child.child.exitCode !== null || child.child.signalCode !== null),
            'Both owned fixtures must be reaped before the scenario returns');
        assert.equal(unhandled.length, 0, 'No derived Promise rejection may escape observation');
        const scenario = JSON.parse(fs.readFileSync(path.join(directory, 'scenario.json'), 'utf8'));
        assert.equal(scenario.status, 'FAIL');
        assert.match(scenario.error, /controlled sender-service log write failure/);
    } finally {
        clearTimeout(timer);
        fs.writeFileSync = originalWrite;
        for (const child of children) child.cancel();
        await Promise.allSettled(children.map(child => child.completed));
        process.off('unhandledRejection', onUnhandled);
    }
    originalWrite.call(fs, options.report, JSON.stringify({ status: 'PASS', checks: 17,
        coverage: 'Actual generated sender, two owned fixtures, log failure, first cause, joined cleanup and ten result status/body controls' }, null, 2));
    console.log('SENDER_FAILURE_INTEGRITY_PASS checks=17');
}

process.exitCode = 125;
main().then(() => { if (process.exitCode === 125) process.exitCode = 0; })
    .catch(error => { console.error(error.stack || error); process.exitCode = 1; });