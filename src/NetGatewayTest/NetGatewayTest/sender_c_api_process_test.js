'use strict';
const Deadline = require('./NetTestDeadline');

// Real C++ facade -> ProcessWork -> opaque client gateway -> endpoint TLS service.
const fs = require('fs');
const path = require('path');
const assert = require('assert').strict;
const { start } = require('./local_link_gateway_process_test');

async function main() {
    const options = {};
    for (const argument of process.argv.slice(2)) {
        const split = argument.indexOf('=');
        const key = argument.slice(0, split);
        assert.ok(split > 0 && ['--server', '--client', '--test', '--output'].includes(key) && !options[key]);
        options[key] = argument.slice(split + 1);
    }
    for (const key of ['--server', '--client', '--test', '--output']) assert.ok(options[key], key);
    const output = path.resolve(options['--output']);
    assert.ok(!fs.existsSync(output), 'Use a new owned report directory');
    fs.mkdirSync(output, { recursive: true });
    const diagnostic = false; // 所有桌面入口均经真实Guard，固定和自动发现两条路径都必须执行。
    let report;
    let failure;
    const children = [];
    const deadline = new Deadline(30000, "sender_c_api test");
    // 所有启动均属于本轮；超时或取消后不得在清理快照之外新增子进程。
    const ownedStart = (...parameters) => { deadline.check(); return start(...parameters); };
    const run = (binary, args, name, pattern) => {
        const entry = ownedStart(path.resolve(binary), args, name, output, pattern);
        children.push(entry);
        return entry;
    };
    try {
        await (async () => {
            const server = run(options['--server'], ['--protocol=3', '--listen=127.0.0.1', '--port=0',
                '--identity-directory=' + path.join(output, 'identity'), '--stop-file=' + path.join(output, 'server.stop'),
                '--run-for-ms=35000'], 'server', /GATEWAY_READY port=(\d+) pid=(\d+)/);
            const serverReady = await deadline.wait(server.ready);
            const service = run(options['--server'], ['--self-test-service=' + serverReady[2],
                '--stop-file=' + path.join(output, 'service.stop'), '--run-for-ms=35000'], 'service', /SERVICE_PROBE_READY pid=(\d+)/);
            await deadline.wait(service.ready);
            const client = run(options['--client'], ['--protocol=3', '--address=127.0.0.1', '--port=' + serverReady[1],
                '--cache-file=' + path.join(output, 'client.cache'), '--stop-file=' + path.join(output, 'client.stop'),
                '--run-for-ms=35000'], 'client', /CLIENT_STACK_STARTED pid=(\d+)/);
            const clientReady = await deadline.wait(client.ready);
            for (const [name, pid] of [['fixed', clientReady[1]], [diagnostic ? 'fixed-again' : 'automatic', diagnostic ? clientReady[1] : '0']]) {
                const endpoint = run(options['--test'], ['--facade-service-client=' + pid], name, /CPP_SENDER_CLIENT_PASS/);
                const result = await deadline.wait(endpoint.completed);
                assert.equal(result.code, 0, result.stdout);
                assert.match(result.stdout, /CPP_SENDER_CLIENT_PASS/);
            }
            // Diagnostic hosts bypass the production singleton and must never discover or replace it.
            if (!diagnostic) {
            const other = run(options['--client'], ['--protocol=3', '--address=127.0.0.1', '--port=' + serverReady[1],
                '--cache-file=' + path.join(output, 'other.cache'), '--stop-file=' + path.join(output, 'other.stop'),
                '--run-for-ms=35000'], 'other', /CLIENT_STACK_STARTED pid=(\d+)/);
            assert.equal((await deadline.wait(other.completed)).code, 0);
            assert.match(fs.readFileSync(path.join(output, 'other.json'), 'utf8'), /CLIENT_STACK_REUSED/);
            }
            const retained = run(options['--test'], ['--facade-service-client=' + (diagnostic ? clientReady[1] : '0')], 'retained', /CPP_SENDER_CLIENT_PASS/);
            assert.equal((await deadline.wait(retained.completed)).code, 0, 'Second launch must leave the original usable');
            // 服务依赖网关；按依赖逆序退出，正常收尾不能额外注入一次网关故障。
            fs.writeFileSync(path.join(output, 'client.stop'), '');
            fs.writeFileSync(path.join(output, 'service.stop'), '');
            const stopped = await deadline.wait(Promise.all([client.completed, service.completed]));
            assert.ok(stopped.every(entry => entry.code === 0 && !entry.signal));
            fs.writeFileSync(path.join(output, 'server.stop'), '');
            const serverStopped = await deadline.wait(server.completed);
            assert.ok(serverStopped.code === 0 && !serverStopped.signal);
            assert.equal((stopped[1].stdout.match(/SERVICE_PROBE_ECHO pid=\d+ size=65537\b/g) || []).length, 3);
        })();
        report = JSON.stringify({ pass: true, fixedPid: true, discoveredPid: !diagnostic, diagnosticOnly: diagnostic,
            payloadBytes: 65537, wrongTargetRejected: true, duplicateLaunchReused: !diagnostic,
            reentrantDestroyRejected: true, recreateAfterDestroy: true }, null, 2);

    } catch (error) {
        failure = error;
    }
    try {
        await Deadline.finish(deadline, [], children, failure);
    } catch (error) {
        fs.writeFileSync(path.join(output, 'failure.json'), JSON.stringify({ error: String(error.stack || error) }, null, 2));
        throw error;
    }
    fs.writeFileSync(path.join(output, 'result.json'), report);
    console.log('Real NetSender C++ facade lifecycle and opaque gateway round trip: PASS');
}

process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || String(error)); process.exitCode = 1; });