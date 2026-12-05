'use strict';
const Deadline = require('./NetTestDeadline');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const assert = require('node:assert/strict');
const { performance } = require('node:perf_hooks');
const { start } = require('./local_link_gateway_process_test');
const { TcpSocketHost } = require('./service_gateway_process_test');
const { NetInterfaceRuntime } = require('./NetInterfaceRuntime');
const { createServiceClient } = require('./NetWxClient');

async function main() {
    const args = Object.fromEntries(process.argv.slice(2).map(value => {
        const at = value.indexOf('='); assert.ok(at > 0); return [value.slice(0, at), value.slice(at + 1)];
    }));
    for (const key of ['--server', '--module', '--output']) assert.ok(args[key], key);
    const output = path.resolve(args['--output']);
    assert.ok(!fs.existsSync(output)); fs.mkdirSync(output, { recursive: true });
    let report;
    let failure;
    const children = [], clients = [];
    const deadline = new Deadline(50000, "channel_capacity test");
    // 所有启动均属于本轮；超时或取消后不得在清理快照之外新增子进程。
    const ownedStart = (...parameters) => { deadline.check(); return start(...parameters); };
    const launch = (name, parameters, ready) => {
        const child = ownedStart(path.resolve(args['--server']), parameters.concat([
            '--stop-file=' + path.join(output, name + '.stop'), '--run-for-ms=55000']), name, output, ready);
        children.push(child); return child;
    };
    try {
        await (async () => {
            const gateway = launch('gateway', ['--listen=127.0.0.1', '--port=0',
                '--identity-directory=' + path.join(output, 'identity')], /GATEWAY_READY port=(\d+) pid=(\d+)/);
            const ready = await deadline.wait(gateway.ready);
            const service = launch('service', ['--self-test-capacity=' + ready[2]], /MANAGED_PROBE_READY/);
            await deadline.wait(service.ready);
            const modulePath = path.resolve(args['--module']);
            const runtime = await deadline.wait(NetInterfaceRuntime.load(require(modulePath), {
                randomSource: async size => Uint8Array.from(crypto.randomBytes(size)),
                moduleOptions: { wasmBinary: require('./read_wasm').readWasm(modulePath) }
            }));
            for (let index = 0; index < 40; ++index) {
                const client = createServiceClient({ runtime, protocol: 3, autoReconnect: false, serviceId: 1,
                    address: '127.0.0.1', port: Number(ready[1]), platform: 3,
                    deviceId: Uint8Array.from(crypto.randomBytes(16)), createSocket: () => new TcpSocketHost(),
                    clock: () => performance.now() });
                clients.push(client); await deadline.wait(client.connect());
            }
            assert.ok(clients.every(client => client.ready));
            assert.ok(clients.every(client => client.negotiated && client.negotiated.maxRequests === 8),
                'service fixture offers 8; every real handshake must negotiate an independent 8-request window');
            const body = Uint8Array.from(crypto.randomBytes(4097));
            for (const client of clients) assert.deepEqual(Buffer.from(await deadline.wait(client.request(1, 0x7352, body, 4000))), Buffer.from(body));
            const hold = path.join(output, 'service.stop.hold');
            fs.writeFileSync(hold, '');
            const pending = Array.from({ length: 8 }, () => clients[0].request(1, 0x7351, body, 4000));
            pending.forEach(item => item.catch(() => {}));
            const ids = pending.map(item => item.requestId.join(':'));
            assert.equal(new Set(ids).size, 8, 'eight distinct admitted request IDs');
            assert.throws(() => {
                const unexpected = clients[0].request(1, 0x7351, body, 4000);
                // An incorrectly admitted request still needs rejection observation during failing cleanup.
                if (unexpected && typeof unexpected.catch === 'function') unexpected.catch(() => {});
            },
                error => error && error.code === -3, 'ninth request must fail immediate admission with NI_LIMIT');
            for (const item of pending) item.cancel();
            const settled = await deadline.wait(Promise.allSettled(pending));
            for (const item of settled) assert.ok(item.status === 'rejected' && item.reason && item.reason.code === -10,
                'each admitted request must finish with NI_CANCELLED, not timeout');
            fs.unlinkSync(hold);
            assert.deepEqual(Buffer.from(await deadline.wait(clients[1].request(1, 0x7352, body, 4000))), Buffer.from(body));
            clients.forEach(client => client.dispose());
            fs.writeFileSync(path.join(output, 'service.stop'), '');
            assert.equal((await deadline.wait(service.completed)).code, 0);
            fs.writeFileSync(path.join(output, 'gateway.stop'), '');
            assert.equal((await deadline.wait(gateway.completed)).code, 0);
            report = JSON.stringify({ pass: true, online: 40,
                negotiatedRequestLimit: 8, limitSource: 'service-fixture', ninthRequestRejected: true, remainingClientHealthy: true }, null, 2);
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
    console.log('PASS 40 online channels, independently negotiated 8-request windows, cancellation and remaining client health');
}
process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || String(error)); process.exitCode = 1; });