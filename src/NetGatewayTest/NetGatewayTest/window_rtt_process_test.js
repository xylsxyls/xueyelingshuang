'use strict';
const Deadline = require('./NetTestDeadline');
// Real TCP/native gateways/Wasm with a deterministic 50 ms delivery delay in each direction.
// This is an injected RTT test, not a public-Internet bandwidth benchmark.
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const assert = require('node:assert/strict');
const { performance } = require('node:perf_hooks');
const { start } = require('./local_link_gateway_process_test');
const { TcpSocketHost } = require('./service_gateway_process_test');
const { NetPeerRuntime } = require('./NetInterfaceRuntime');
const { createServiceClient } = require('../../CookWx/network/NetWxClient');

class DelayedSocket extends TcpSocketHost {
    constructor() { super(); this.timers = new Set(); this.queued = 0; }
    later(bytes, callback) {
        this.queued += bytes;
        if (this.queued > 4 * 1048576) throw new Error('RTT host queue exceeded');
        const timer = setTimeout(() => { this.timers.delete(timer); this.queued -= bytes; callback(); }, 50);
        this.timers.add(timer);
    }
    onMessage(callback) { super.onMessage(event => this.later(event.message.byteLength, () => callback(event))); }
    write(bytes) { const copy = bytes.slice(0); this.later(copy.byteLength, () => super.write(copy)); }
    connect(options) { super.connect(options); this.socket.setNoDelay(true); }
    close() { for (const timer of this.timers) clearTimeout(timer); this.timers.clear(); this.queued = 0; super.close(); }
}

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
    const deadline = new Deadline(50000, "window_rtt test");
    // 所有启动均属于本轮；超时或取消后不得在清理快照之外新增子进程。
    const ownedStart = (...parameters) => { deadline.check(); return start(...parameters); };
    const launch = (name, parameters, ready, environment) => {
        const child = ownedStart(path.resolve(args['--server']), parameters.concat([
            '--stop-file=' + path.join(output, name + '.stop'), '--run-for-ms=55000']), name, output, ready, environment);
        children.push(child); return child;
    };
    try {
        await (async () => {
            const gateway = launch('gateway', ['--listen=127.0.0.1', '--port=0', '--identity-directory=' + path.join(output, 'identity')],
                /GATEWAY_READY port=(\d+) pid=(\d+)/);
            const ready = await deadline.wait(gateway.ready);
            const entry = path.resolve(args['--module']);
            const runtime = await deadline.wait(NetPeerRuntime.load(require(entry), {
                randomSource: async size => Uint8Array.from(crypto.randomBytes(size)),
                createSocket: () => new DelayedSocket(),
                moduleOptions: { wasmBinary: require('./read_wasm').readWasm(entry) }
            }));
            const payload = Uint8Array.from(crypto.randomBytes(786432));
            const measurements = [];
            for (const windowBytes of [65536, 1048576]) {
                // The actual service admission declares the window. Do not pass an ignored JS option.
                const serviceName = 'service-' + windowBytes;
                const service = launch(serviceName, ['--self-test-service=' + ready[2]], /SERVICE_PROBE_READY/,
                    { NET_GATEWAY_TEST_WINDOW_BYTES: String(windowBytes) });
                await deadline.wait(service.ready);
                const client = createServiceClient({ runtime, protocol: 3, autoReconnect: false, serviceId: 1,
                    address: '127.0.0.1', port: Number(ready[1]), platform: 2, deviceId: Uint8Array.from(crypto.randomBytes(16)),
                    createSocket: () => new DelayedSocket(), clock: () => performance.now() });
                clients.push(client); await deadline.wait(client.connect());
                const began = performance.now();
                for (let round = 0; round < 4; ++round)
                    assert.deepEqual(Buffer.from(await deadline.wait(client.request(1, 0x7345, payload, 10000))), Buffer.from(payload));
                const elapsedMs = Math.round(performance.now() - began);
                measurements.push({ windowBytes, elapsedMs, uploadBytes: payload.length * 4, downloadBytes: payload.length * 4 });
                client.dispose();
                fs.writeFileSync(path.join(output, serviceName + '.stop'), '');
                const stopped = await deadline.wait(service.completed);
                assert.equal(stopped.code, 0);
                const observed = [...stopped.stdout.matchAll(/SERVICE_PROBE_WINDOW channel=\d+ bytes=(\d+)/g)].map(match => Number(match[1]));
                assert.ok(observed.length > 0 && observed.every(bytes => bytes === windowBytes), 'Actual negotiated window must match the fixture');
            }
            assert.ok(measurements[1].elapsedMs < measurements[0].elapsedMs * 0.7, 'Negotiated window did not remove the injected RTT bottleneck');
            fs.writeFileSync(path.join(output, 'gateway.stop'), ''); assert.equal((await deadline.wait(gateway.completed)).code, 0);
            report = JSON.stringify({ pass: true, injectedRttMs: 100, measurements }, null, 2);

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
    console.log(JSON.stringify(JSON.parse(report).measurements));
}
process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || String(error)); process.exitCode = 1; });