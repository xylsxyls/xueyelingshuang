'use strict';
const Deadline = require('./NetTestDeadline');

// A deliberately blocked service consumer shares IPC and NODE links with a healthy
// client. Real production endpoints must close only the stalled channel.
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const assert = require('assert').strict;
const { performance } = require('perf_hooks');
const { start } = require('./local_link_gateway_process_test');
const { TcpSocketHost } = require('./service_gateway_process_test');
const { NetPeerRuntime } = require('./NetInterfaceRuntime');
const { createServiceClient } = require('../../CookWx/network/NetWxClient');
const delay = value => new Promise(resolve => setTimeout(resolve, value));

async function main() {
    const args = {};
    for (const value of process.argv.slice(2)) {
        const split = value.indexOf('=');
        const key = value.slice(0, split);
        assert.ok(split > 0 && ['--server', '--module', '--output'].includes(key) && !args[key]);
        args[key] = value.slice(split + 1);
    }
    for (const key of ['--server', '--module', '--output']) assert.ok(args[key], key);
    const output = path.resolve(args['--output']);
    assert.ok(!fs.existsSync(output));
    fs.mkdirSync(output, { recursive: true });
    let report;
    let failure;
    const children = [], clients = [];
    const deadline = new Deadline(25000, "slow_channel test");
    // 所有启动均属于本轮；超时或取消后不得在清理快照之外新增子进程。
    const ownedStart = (...parameters) => { deadline.check(); return start(...parameters); };
    const run = (name, options, ready) => {
        const item = ownedStart(path.resolve(args['--server']), options.concat([
            '--stop-file=' + path.join(output, name + '.stop'), '--run-for-ms=30000']), name, output, ready);
        children.push(item);
        return item;
    };
    try {
        await (async () => {
            const a = run('entry', ['--protocol=3', '--listen=127.0.0.1', '--port=0',
                '--identity-directory=' + path.join(output, 'entry-identity')], /GATEWAY_READY port=(\d+) pid=(\d+)/);
            const readyA = await deadline.wait(a.ready);
            const b = run('target', ['--protocol=3', '--listen=127.0.0.1', '--port=0',
                '--identity-directory=' + path.join(output, 'target-identity'), '--seeds=127.0.0.1:' + readyA[1]],
                /GATEWAY_READY port=(\d+) pid=(\d+)/);
            const readyB = await deadline.wait(b.ready);
            const service = run('service', ['--self-test-service=' + readyB[2]], /SERVICE_PROBE_READY/);
            await deadline.wait(service.ready);
            await deadline.wait(delay(2500));
            const modulePath = path.resolve(args['--module']);
            const runtime = await deadline.wait(NetPeerRuntime.load(require(modulePath), {
                randomSource: size => Promise.resolve(Uint8Array.from(crypto.randomBytes(size))),
                createSocket: () => new TcpSocketHost(),
                moduleOptions: { noInitialRun: true, wasmBinary: require('./read_wasm').readWasm(modulePath) }
            }));
            let closed = 0;
            for (let index = 0; index < 2; ++index) {
                const client = createServiceClient({ runtime, protocol: 3, autoReconnect: false,
                    serviceId: 1, address: '127.0.0.1', port: Number(readyA[1]), platform: 2,
                    deviceId: Uint8Array.from(crypto.randomBytes(16)), clock: () => performance.now(),
                    createSocket: () => new TcpSocketHost(), onClose: () => {
                        if (index === 0) { ++closed; clients[0].dispose(); }
                    }
                });
                clients.push(client);
                await deadline.wait(client.connect());
            }
            const pending = [clients[0].request(1, 0x7350, new Uint8Array(1), 15000),
                clients[0].request(1, 0x7345, Uint8Array.from(crypto.randomBytes(1048560)), 15000)];
            const results = Promise.allSettled(pending);
            const began = performance.now();
            let healthy = 0;
            do {
                const body = Uint8Array.from(crypto.randomBytes(65537));
                const reply = await deadline.wait(clients[1].request(1, 0x7345, body, 2500));
                assert.ok(Buffer.from(reply).equals(Buffer.from(body)));
                ++healthy;
                await deadline.wait(delay(150));
            } while (performance.now() - began < 7500);
            const ended = await deadline.wait(results);
            assert.ok(ended.every(item => item.status === 'rejected'), 'Stalled work must not report success');
            assert.equal(closed, 1, 'Exactly one terminal notification for the stalled channel');
            assert.ok(healthy >= 10 && clients[1].ready, 'Healthy client stopped progressing');
            clients.forEach(client => client.dispose());
            const releaseDeadline = performance.now() + 3000;
            while (clients.some(client => !client.released) && performance.now() < releaseDeadline) await deadline.wait(delay(5));
            assert.ok(performance.now() < releaseDeadline && clients.every(client => client.released), 'All client handles must quiesce');
            assert.equal(closed, 1, 'Cleanup repeated the stalled generation terminal');
            // 服务正常停止期间仍需网关处理终态，不能同时撤销它依赖的IPC端点。
            fs.writeFileSync(path.join(output, 'service.stop'), '');
            assert.equal((await deadline.wait(children[2].completed)).code, 0, 'Service shutdown');
            for (const name of ['entry', 'target']) fs.writeFileSync(path.join(output, name + '.stop'), '');
            const completed = await deadline.wait(Promise.all(children.map(item => item.completed)));
            assert.ok(completed.every(item => item.code === 0));
            assert.match(completed[2].stdout, /SERVICE_PROBE_STALLED/);
            assert.match(completed[2].stdout, /SERVICE_PROBE_STALL_CLOSED/);
            report = JSON.stringify({ pass: true, healthyReplies: healthy,
                sameServiceProcess: true, sharedNodeLink: true, stalledTerminalCallbacks: closed, allClientsReleased: true,
                host: 'Production Wasm/native TCP, not WeChat GUI' }, null, 2);
        })();

    } catch (error) {
        failure = error;
    }
    try {
        await Deadline.finish(deadline, clients, children, failure);
    } catch (error) {
        fs.writeFileSync(path.join(output, 'failure.json'), JSON.stringify({ error: String(error.stack || error) }, null, 2));
        throw error;
    }
    fs.writeFileSync(path.join(output, 'result.json'), report);
    console.log('Shared NODE/IPC slow-channel isolation: PASS');
}
process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 1; });