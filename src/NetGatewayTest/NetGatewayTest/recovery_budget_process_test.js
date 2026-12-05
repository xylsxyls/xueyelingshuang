'use strict';
const Deadline = require('./NetTestDeadline');
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const assert = require('assert').strict;
const { performance } = require('perf_hooks');
const { start } = require('./local_link_gateway_process_test');
const { TcpSocketHost } = require('./service_gateway_process_test');
const { NetInterfaceRuntime } = require('./NetInterfaceRuntime');
const { createServiceClient } = require('./NetWxClient');

async function main() {
    const args = {};
    for (const value of process.argv.slice(2)) {
        const split = value.indexOf('='), key = value.slice(0, split);
        assert.ok(split > 0 && ['--server', '--test', '--module', '--output'].includes(key) && !args[key]);
        args[key] = value.slice(split + 1);
    }
    for (const key of ['--server', '--test', '--module', '--output']) assert.ok(args[key]);
    const output = path.resolve(args['--output']);
    assert.ok(!fs.existsSync(output));
    fs.mkdirSync(output, { recursive: true });
    let report;
    let failure;
    const children = [];
    const deadline = new Deadline(42000, "recovery_budget test");
    // 所有启动均属于本轮；超时或取消后不得在清理快照之外新增子进程。
    const ownedStart = (...parameters) => { deadline.check(); return start(...parameters); };
    let client;
    try {
        await (async () => {
            const server = ownedStart(path.resolve(args['--server']), ['--protocol=3', '--listen=127.0.0.1', '--port=0',
                '--identity-directory=' + path.join(output, 'identity'), '--stop-file=' + path.join(output, 'stop'),
                '--run-for-ms=45000'], 'gateway', output, /GATEWAY_READY port=(\d+) pid=(\d+)/);
            children.push(server);
            const ready = await deadline.wait(server.ready);
            const native = ownedStart(path.resolve(args['--test']), ['--unavailable-service=127.0.0.1:' + ready[1]],
                'native', output, /UNAVAILABLE_SERVICE_PASS/);
            children.push(native);
            const modulePath = path.resolve(args['--module']);
            const runtime = await deadline.wait(NetInterfaceRuntime.load(require(modulePath), {
                randomSource: size => Promise.resolve(Uint8Array.from(crypto.randomBytes(size))),
                moduleOptions: { noInitialRun: true, wasmBinary: require('./read_wasm').readWasm(modulePath) }
            }));
            client = createServiceClient({ runtime, protocol: 3, serviceId: 77, address: '127.0.0.1', port: Number(ready[1]),
                platform: 2, deviceId: Uint8Array.from(crypto.randomBytes(16)), clock: () => performance.now(),
                createSocket: () => new TcpSocketHost() });
            const began = performance.now();
            await deadline.wait(assert.rejects(client.connect(), /恢复连接超时/));
            const elapsed = Math.round(performance.now() - began);
            assert.ok(elapsed >= 29500 && elapsed < 34000 && client.disposed);
            const finished = await deadline.wait(native.completed);
            assert.equal(finished.code, 0, finished.stdout);
            assert.match(finished.stdout, /UNAVAILABLE_SERVICE_PASS/);
            fs.writeFileSync(path.join(output, 'stop'), '');
            assert.equal((await deadline.wait(server.completed)).code, 0);
            report = JSON.stringify({ pass: true, nativeBudget: '30 seconds',
                wasmMilliseconds: elapsed, noServiceRegistered: true, noBusinessSubmitted: true }, null, 2);
        })();

    } catch (error) {
        failure = error;
    }
    try {
        await Deadline.finish(deadline, [client], children, failure);
    } catch (error) {
        fs.writeFileSync(path.join(output, 'failure.json'), JSON.stringify({ error: String(error.stack || error) }, null, 2));
        throw error;
    }
    fs.writeFileSync(path.join(output, 'result.json'), report);
    console.log('Native/Wasm missing-service total recovery budget: PASS');
}
process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 1; });