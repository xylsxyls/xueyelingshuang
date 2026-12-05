'use strict';
const Deadline = require('./NetTestDeadline');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const { NetPeerRuntime } = require('./NetInterfaceRuntime');
const { performance } = require('node:perf_hooks');
const { start } = require('./local_link_gateway_process_test');
const { TcpSocketHost } = require('./service_gateway_process_test');
const { createServiceClient } = require('../../CookWx/network/NetWxClient');
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));

async function applicationBridge(runtime, port, deadline) {
    const callbacks = { ready: 0, closed: 0 };
    const client = createServiceClient({ protocol: 3, runtime, platform: 3, serviceId: 1,
        address: '127.0.0.1', port, deviceId: new Uint8Array(16).fill(0x73),
        onReady() { ++callbacks.ready; }, onClose() { ++callbacks.closed; } });
    try {
        assert.equal(await deadline.wait(client.connect()), client);
        assert.equal(callbacks.ready, 1);
        const pin = client.connection();
        assert.ok(pin.ready);
        const payload = Uint8Array.from({ length: 65537 }, (_, index) => (index * 17 + 3) & 255);
        let requested;
        const response = client.requestWithBuilder(1, 0x7345, id => { requested = id; return payload; }, 5000);
        assert.deepEqual(response.requestId, requested);
        assert.deepEqual(await deadline.wait(response), payload);
        response.cancel();
        const sentinel = new Error('Application builder failed before any payload was sent');
        const failed = client.requestWithBuilder(1, 0x7345, () => { throw sentinel; }, 5000);
        await deadline.wait(assert.rejects(failed, error => error === sentinel));
        assert.ok(client.ready);
        assert.equal(client.callbacks.size, 0);
        const interrupted = client.request(1, 0x7345, payload, 5000);
        const settled = assert.rejects(interrupted, error => error.code < 0);
        for (const state of runtime.hosts.values()) if (state.socket) state.socket.close();
        await deadline.wait(settled);
        const recoveryDeadline = performance.now() + 10000;
        while ((!client.ready || callbacks.ready !== 2) && performance.now() < recoveryDeadline) await deadline.wait(delay(5));
        assert.ok(performance.now() < recoveryDeadline, "Recovery completed after local deadline");
        assert.equal(callbacks.ready, 2);
        assert.equal(callbacks.closed, 1);
        assert.equal(pin.ready, false);
        assert.notEqual(client.connection().generation, pin.generation);
        assert.throws(() => pin.sendFrame([9, 1, 1, 0, 1], new Uint8Array()), /generation has ended/);
        pin.fail(new Error('Late file callback'));
        assert.ok(client.ready);
        assert.deepEqual(await deadline.wait(client.request(1, 0x7345, payload, 5000)), payload);
        client.dispose();
        assert.equal(pin.ready, false);
        assert.throws(() => pin.sendFrame([9, 1, 1, 0, 1], new Uint8Array()), /generation has ended/);
        pin.fail(new Error('Late file completion must not affect a future generation'));
        const releasedBy = performance.now() + 2000;
        while (!client.released && performance.now() < releasedBy) await deadline.wait(delay(5));
        assert.ok(performance.now() < releasedBy, "Release completed after local deadline");
        assert.equal(client.released, true);
        assert.equal(callbacks.closed, 2);
        return { authenticatedRoundTrips: 2, builderCancellation: true, nativeRecovery: true, staleFileGenerationRejected: true };
    } finally {
        client.dispose();
        const releasedBy = performance.now() + 2000;
        while (!client.released && performance.now() < releasedBy) await delay(5);
        assert.ok(performance.now() < releasedBy, "Release completed after local deadline");
        assert.equal(client.released, true);
    }
}

async function exchange(entry, bits, port, deadline) {
    const runtime = await deadline.wait(NetPeerRuntime.load(require(entry), {
        moduleOptions: { wasmBinary: require('./read_wasm').readWasm(entry) },
        createSocket: () => new TcpSocketHost(), randomSource: size => crypto.randomBytes(size) }));
    const clients = [];
    const observations = [];
    try {
        for (let platform = 1; platform <= 3; ++platform) {
            const state = { platform, ready: false, request: 0n, sent: false, received: false, closed: 0, error: null,
                payload: Uint8Array.from({ length: 65537 }, (_, index) => (index * 31 + platform) & 255) };
            // 回调断言的失败由测试主循环观察，不依赖被测库是否吞下用户回调异常。
            const observe = action => (...args) => {
                try { action(...args); } catch (error) { state.error = error; }
            };
            const client = runtime.createSender({
                onSessionReady: observe((generation, requests, chunk) => {
                    assert.equal(typeof generation, 'bigint');
                    assert.ok(requests > 0 && chunk >= 1024);
                    const pending = client.beginRequest(1, 0x7345, 5000);
                    assert.equal(pending.result, 0);
                    assert.ok(pending.requestId > 0n);
                    state.request = pending.requestId;
                    state.ready = true;
                }),
                onSessionResult: observe((generation, requestId, product, type, status, bytes) => {
                    assert.equal(requestId, state.request);
                    assert.equal(product, 1);
                    assert.equal(type, 0x7345);
                    assert.equal(status, 0);
                    assert.deepEqual(bytes, state.payload);
                    assert.equal(state.received, false);
                    state.received = true;
                }),
                onSessionFrame() { state.error = new Error('Unexpected application push'); },
                onSessionClosed() { ++state.closed; }
            });
            clients.push(client);
            observations.push(state);
            assert.equal(client.prepareGateway(), 0);
            assert.equal(runtime.configureGateways(client, '127.0.0.1:' + port, ''), 0);
            assert.equal(client.connectServiceGateway(1, { address: '127.0.0.1', port, platform,
                device: new Uint8Array(16).fill(0x40 + platform), maxChunk: 65536, timeoutMs: 5000 }), 0);
        }
        const releasedBy = performance.now() + 12000;
        while (observations.some(state => !state.received) && performance.now() < releasedBy) {
            for (let index = 0; index < clients.length; ++index) {
                const client = clients[index];
                const state = observations[index];
                client.pollGateway();
                if (state.error) throw state.error;
                if (runtime.lastBindingError) throw runtime.lastBindingError;
                if (state.ready && !state.sent) {
                    const result = client.postRequest(state.request, state.payload);
                    assert.ok(result === 0 || result === -3);
                    state.sent = result === 0;
                }
            }
            await deadline.wait(delay(1));
        }
        assert.ok(performance.now() < releasedBy && observations.every(state => state.ready && state.sent && state.received && !state.error),
            JSON.stringify(observations.map(state => ({ platform: state.platform, ready: state.ready, sent: state.sent,
                received: state.received, closed: state.closed }))));
        for (const client of clients) {
            client.closeGateway(0);
            assert.equal(client.lastGatewayError(), 0);
        }
        for (let step = 0; step < 20; ++step) {
            for (const client of clients) client.pollGateway();
            await deadline.wait(delay(1));
        }
        for (const client of clients) assert.equal(client.releaseGateway(), 0);
        assert.equal(runtime.hosts.size, 0);
        assert.ok(observations.every(state => state.closed === 1 && !state.error));
        const application = await applicationBridge(runtime, port, deadline);
        assert.equal(runtime.hosts.size, 0);
        return { bits, platforms: [1, 2, 3], payloadBytesEachDirection: 65537, clients: clients.length,
            authenticatedRoundTrips: observations.filter(state => state.received).length, application, status: 'PASS' };
    } finally {
        for (const client of clients) {
            client.closeGateway(0);
            for (let step = 0; step < 10 && client.releaseGateway() !== 0; ++step) { client.pollGateway(); await delay(1); }
        }
        runtime.dispose();
    }
}

async function main() {
    const [serverPath, modulePath, destination] = process.argv.slice(2);
    assert.equal(process.argv.length, 5, 'Usage: NetGatewayProcessTests.js <server> <NetPeerAPI.js> <fresh output>');
    assert.ok(serverPath && modulePath && destination);
    const entry = path.resolve(modulePath);
    const bits = require(entry).sdk.bits;
    assert.ok(bits === 32 || bits === 64);
    const output = path.resolve(destination);
    assert.equal(fs.existsSync(output), false, 'Use a new owned directory');
    fs.mkdirSync(output, { recursive: true });
    let report;
    let failure;
    const children = [];
    const deadline = new Deadline(35000, 'Whole NetWork process');
    const ownedStart = (...args) => { deadline.check(); return start(...args); };
    try {
        await (async () => {
            const gateway = ownedStart(path.resolve(serverPath), ['--protocol=3', '--listen=127.0.0.1', '--port=0',
                '--identity-directory=' + path.join(output, 'identity'), '--stop-file=' + path.join(output, 'gateway.stop'),
                '--run-for-ms=40000'], 'gateway', output, /GATEWAY_READY port=(\d+) pid=(\d+)/);
            children.push(gateway);
            const ready = await deadline.wait(gateway.ready);
            const service = ownedStart(path.resolve(serverPath), ['--self-test-service=' + ready[2],
                '--stop-file=' + path.join(output, 'service.stop'), '--run-for-ms=40000'], 'service', output, /SERVICE_PROBE_READY pid=(\d+)/);
            children.push(service);
            await deadline.wait(service.ready);
            const results = [];
            results.push(await exchange(entry, bits, Number(ready[1]), deadline));
            fs.writeFileSync(path.join(output, 'service.stop'), '');
            const serviceStopped = await deadline.wait(service.completed);
            assert.ok(serviceStopped.code === 0 && !serviceStopped.signal);
            fs.writeFileSync(path.join(output, 'gateway.stop'), '');
            const gatewayStopped = await deadline.wait(gateway.completed);
            assert.ok(gatewayStopped.code === 0 && !gatewayStopped.signal);
            report = JSON.stringify(results, null, 2);

        })();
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
    for (const result of JSON.parse(report)) console.log(JSON.stringify(result));
}

process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack); process.exitCode = 1; });