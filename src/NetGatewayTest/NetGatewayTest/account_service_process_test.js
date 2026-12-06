'use strict';

// Actual gateway and AccountServer processes. Credentials and databases are
// isolated test resources; neither real user data nor existing processes change.
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const { start: observe } = require('./NetTestProcessHost');
const { start: gatewayStart } = require('./local_link_gateway_process_test');
const fixture = require('./NetGatewayFixture');
const { performance } = require('node:perf_hooks');
const NetTestDeadline = require('./NetTestDeadline');

// Shared fixtures for account process tests; importing this file does not start processes.
// Test databases are always random and separate from the production account schema.
function createMysqlTestConfig(source, destination) {
  assert.ok(path.isAbsolute(source || ''), 'An explicit absolute --mysql-config is required')
  const text = fs.readFileSync(source, 'utf8').replace(/^\uFEFF/, '')
  assert.ok(Buffer.byteLength(text) <= 16384, 'MySQL test INI too large')
  let section = ''
  const values = {}
  for (const line of text.split(/\r?\n/)) {
    const header = /^\s*\[([^\]]+)\]\s*$/.exec(line)
    if (header) { section = header[1].toLowerCase(); continue }
    const field = /^\s*([A-Za-z]+)\s*=(.*)$/.exec(line)
    if (section === 'mysql' && field) values[field[1].toLowerCase()] = field[2].trim()
  }
  assert.ok(['127.0.0.1', 'localhost', '::1'].includes(values.host), 'Tests require explicit local MySQL')
  assert.ok(/^\d{1,5}$/.test(values.port || '') && Number(values.port) > 0 && Number(values.port) < 65536, 'Invalid MySQL port')
  assert.ok(values.user, 'MySQL test user is required')
  const database = 'account_nettest_' + crypto.randomBytes(12).toString('hex')
  const output = `[MySQL]\nHost=${values.host}\nPort=${values.port}\nUser=${values.user}\nPassword=${values.password || ''}\nDatabase=${database}\n`
  fs.writeFileSync(destination, output, { flag: 'wx', mode: 0o600 })
  return destination
}

// Deliberately bypass the client proof guard: the actual service must reject fabricated
// credentials. ACCOUNT_UNAUTHORIZED (not missing-field INVALID) also proves both forwarding
// layers preserve the new password/proof parameters. No real account is changed.
async function probePasswordRoute(runtime, network, product, deadline, protocol) {
    const { NetInterfaceMessage } = require('./NetInterfaceMessage');
    assert.ok(protocol, 'Matching Account protocol constants are required');
    const A = protocol;
    const cases = [
        [A.ACCOUNT_RESET_PASSWORD, [[A.ACCOUNT_FIELD_VERIFICATION, 'a'.repeat(64)], [A.ACCOUNT_FIELD_NEW_PASSWORD, 'fixture-new-password']]],
        [A.ACCOUNT_VERIFY_PASSWORD_SMS, [[A.ACCOUNT_FIELD_CHALLENGE, 'b'.repeat(32)], [A.ACCOUNT_FIELD_CODE, '123456']]]
    ];
    for (const [operation, fields] of cases) {
        if (deadline) deadline.check();
        const message = new NetInterfaceMessage(runtime);
        let body;
        try {
            const productBytes = Buffer.alloc(4);
            productBytes.writeInt32LE(product);
            message.setValue(0, A.ACCOUNT_FIELD_PRODUCT, 1, Uint8Array.from(productBytes));
            for (const [key, value] of fields) message.setValue(0, key, 4, Uint8Array.from(Buffer.from(value)));
            body = message.encode();
            if (deadline) deadline.check();
            const pending = network.requestWithBuilder(product, operation, () => body, 10000);
            const response = await (deadline ? deadline.wait(pending) : pending);
            message.parse(response);
            const result = message.getValue(0, A.ACCOUNT_FIELD_RESULT);
            assert.ok(result && result.type === 1 && result.bytes.length === 4, 'Missing authoritative account result');
            assert.equal(Buffer.from(result.bytes).readInt32LE(), A.ACCOUNT_UNAUTHORIZED, 'New operation/fields were lost or forged proof was accepted');
        } finally {
            if (body) body.fill(0);
            message.dispose();
        }
    }
}

async function bounded(promise, ms, label, deadline) {
    const local = new NetTestDeadline(ms, label);
    try { return await local.wait(deadline ? deadline.wait(promise) : promise); }
    finally { local.close(); }
}

async function main() {
    const args = {};
    for (const argument of process.argv.slice(2)) {
        const separator = argument.indexOf('=');
        const key = separator < 0 ? argument : argument.slice(0, separator);
        if (!['--gateway', '--account', '--report', '--instant', '--mysql-config'].includes(key) || Object.hasOwn(args, key) ||
            (key === '--instant' ? separator >= 0 : separator < 0 || !argument.slice(separator + 1))) {
            throw new Error('Invalid argument: ' + argument);
        }
        args[key] = separator < 0 ? true : argument.slice(separator + 1);
    }
    if (!args['--instant'] || ['--gateway', '--account', '--report'].some(key => !path.isAbsolute(args[key] || ''))) {
        throw new Error('Required absolute --gateway, --account, --report and --instant');
    }
    assert.ok(!fs.existsSync(args['--report']), 'Use a fresh report');
    const directory = args['--report'] + '.owned';
    fs.mkdirSync(directory);
    const database = createMysqlTestConfig(args['--mysql-config'], path.join(directory, 'AccountServer.ini'));
    const children = new Set();
    const report = { engine: 'actual NTW3 gateway and AccountServer IPC/TLS', cases: [], artifacts: directory };
    const deadline = new NetTestDeadline(90000, 'Account service process test');
    const wait = (pending, ms, label) => bounded(pending, ms, label, deadline);
    let cancelled = false;
    const cancel = () => {
        cancelled = true;
        deadline.close();
        for (const child of children) {
            try { fs.writeFileSync(child.stopFile, 'cancel'); } catch (error) { report.cleanupError = error.message; }
        }
    };
    process.on('SIGINT', cancel);
    process.on('SIGTERM', cancel);

    function start(executable, options, expression, name, manager = false) {
        deadline.check();
        fixture.verify(executable);
        deadline.check();
        const stopFile = path.join(directory, name + '-stop.txt');
        const record = (manager ? gatewayStart : observe)(executable,
            options.concat(['--stop-file=' + stopFile, '--run-for-ms=30000']), name, directory, expression);
        record.stopFile = stopFile;
        children.add(record);
        return record;
    }

    async function stop(record, name) {
        deadline.check();
        const began = performance.now();
        fs.writeFileSync(record.stopFile, 'stop');
        const result = await wait(record.completed, 12000, name + ' graceful exit');
        assert.equal(result.code, 0, result.stdout + result.stderr);
        assert.equal(result.signal, null);
        children.delete(record);
        report[name] = { pid: record.child.pid, stopElapsedMs: Math.round(performance.now() - began),
            stdout: result.stdout, stderr: result.stderr };
        return result;
    }

    const began = performance.now();
    const entry = { id: 1, name: '实际账号服务认证注册、重启恢复与有序退出', state: 'PASS' };
    try {
        const gateway = start(args['--gateway'], ['--protocol=3', '--listen=127.0.0.1', '--port=0',
            '--identity-directory=' + path.join(directory, 'identity')],
            /^GATEWAY_READY port=(\d+) pid=(\d+)\r?$/m, 'gateway', true);
        const listening = await wait(gateway.ready, 10000, 'gateway registration startup');
        assert.equal(Number(listening[2]), gateway.child.pid);
        const options = ['--protocol=3', '--database=' + database, '--gateway-pid=' + gateway.child.pid];
        const first = start(args['--account'], options, /^ACCOUNT_READY endpoint=(\d+) pid=(\d+)\r?$/m, 'account-first');
        const authenticated = await wait(first.ready, 10000, 'actual AccountServer registration');
        assert.equal(Number(authenticated[2]), first.child.pid);
        assert(fs.statSync(database).size > 0);
        const previous = BigInt(authenticated[1]);
        assert.ok(previous > 0n && previous <= 0xffffffffffffffffn, 'Invalid first service identity');
        const stopped = await stop(first, 'account-first');
        assert.ok(stopped.stdout.includes('ACCOUNT_STOPPED'));
        const second = start(args['--account'], options, /^ACCOUNT_READY endpoint=(\d+) pid=(\d+)\r?$/m, 'account-second');
        const replaced = await wait(second.ready, 10000, 'AccountServer reopen and register');
        const current = BigInt(replaced[1]);
        assert.ok(current > 0n && current <= 0xffffffffffffffffn && current !== previous,
            'new service reused old gateway endpoint');
        assert.equal(Number(replaced[2]), second.child.pid);
        assert.equal(cancelled, false);
        await stop(second, 'account-second');
        await stop(gateway, 'gateway');
        deadline.check();
    } catch (error) {
        entry.state = cancelled ? 'CANCELLED' : 'FAIL';
        entry.error = error.stack;
    } finally {
        deadline.close();
        for (const record of children) {
            try {
                fs.writeFileSync(record.stopFile, 'test-finish');
                const result = await bounded(record.completed, 12000, 'owned child cleanup');
                report['unfinished-' + record.child.pid] = result;
            } catch (error) {
                try { record.cancel(); } catch (killError) { report.cleanupError = killError.message; }
                await record.completed.catch(() => {});
                report.cleanupError = error.message;
            }
        }
        process.off('SIGINT', cancel);
        process.off('SIGTERM', cancel);
        if (cancelled && entry.state === 'PASS') entry.state = 'CANCELLED';
    }
    entry.elapsed_ms = Math.round(performance.now() - began);
    report.cases.push(entry);
    fs.writeFileSync(args['--report'], JSON.stringify(report, null, 2));
    console.log(`${entry.id} ${entry.name} ${entry.state}`);
    if (entry.error) console.error(entry.error);
    process.exitCode = entry.state === 'PASS' && !report.cleanupError ? 0 : 1;
}

module.exports = { createMysqlTestConfig, probePasswordRoute };

if (require.main === module) {
    process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack); process.exitCode = 2; });
}