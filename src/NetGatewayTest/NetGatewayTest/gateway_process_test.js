'use strict';

// Current native gateway + real TCP + actual Wasm protocol implementation.
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const net = require('node:net');
const tls = require('node:tls');
const { performance } = require('node:perf_hooks');
const fixture = require('./NetGatewayFixture');
const { NetGatewayTlsSocket } = require('./NetGatewayTlsSocket');
const { start } = require('./local_link_gateway_process_test');
const { TcpSocketHost } = require('./service_gateway_process_test');
const { NetInterfaceRuntime } = require('./NetInterfaceRuntime');
const { createWxClient } = require('./NetWxClient');
const NetTestDeadline = require('./NetTestDeadline');

async function bounded(promise, ms, label, deadline) {
    const local = new NetTestDeadline(ms, label);
    try { return await local.wait(deadline ? deadline.wait(promise) : promise); }
    finally { local.close(); }
}

/** Unexpected exit is a failure even if the process previously printed READY or exits with zero. */
function verifyOwnedExit(result, stopRequested) {
    assert.equal(stopRequested, true, 'Owned child exited before its stop request');
    assert.equal(result.code, 0, 'Owned child failed during shutdown');
    assert.equal(result.signal, null, 'Owned child terminated by signal');
}

/** Require a real connection and bounded plaintext rejection; refusal is not protocol rejection. */
async function plaintextRejected(port, wait, sockets) {
    const socket = net.createConnection({ host: '127.0.0.1', port });
    sockets.push(socket);
    let received = 0, socketError;
    socket.on('data', bytes => { received += bytes.length; });
    socket.on('error', error => { socketError = error; });
    const closed = new Promise(resolve => socket.once('close', resolve));
    try {
        await wait(new Promise((resolve, reject) => {
            socket.once('connect', resolve);
            socket.once('error', reject);
            socket.once('close', () => reject(new Error('Plaintext peer closed before connect')));
        }), 3000, 'plaintext connect');
        socket.write(Buffer.alloc(24, 0x41));
        await wait(closed, 3000, 'plaintext rejection');
        if (socketError && socketError.code !== 'ECONNRESET') throw socketError;
        assert.equal(received, 0, 'Plaintext listener sent an application response');
    } finally { socket.destroy(); }
}

async function main() {
    const args = {};
    for (const argument of process.argv.slice(2)) {
        const split = argument.indexOf('=');
        const key = split < 0 ? argument : argument.slice(0, split);
        if (!['--module', '--executable', '--report', '--cases', '--instant'].includes(key) ||
            Object.hasOwn(args, key) || (key === '--instant' ? split >= 0 : split < 0 || !argument.slice(split + 1))) {
            throw new Error('Invalid argument: ' + argument);
        }
        args[key] = split < 0 ? true : argument.slice(split + 1);
    }
    if (Boolean(args['--instant']) === Boolean(args['--cases']) ||
        ['--module', '--executable', '--report'].some(key => !path.isAbsolute(args[key] || ''))) {
        throw new Error('Required absolute module, executable, report and instant or cases');
    }
    if (args['--cases'] && !/^[1-9][0-9]*(,[1-9][0-9]*)*$/.test(args['--cases'])) throw new Error('Invalid case list');
    const ids = args['--cases'] ? args['--cases'].split(',').map(Number) : [301, 302, 303, 304, 305];
    if (new Set(ids).size !== ids.length || ids.some(id => id < 301 || id > 305)) throw new Error('Unknown or duplicate case');
    assert.ok(!fs.existsSync(args['--report']), 'Use a fresh report');
    const output = args['--report'] + '.owned';
    fs.mkdirSync(output);
    const children = [];
    const clients = [];
    const sockets = [];
    const observeChild = (entry, stop) => {
        entry.stopFile = stop;
        entry.stopRequested = false;
        entry.completed.then(result => {
            try { verifyOwnedExit(result, entry.stopRequested); }
            catch (error) { report.cleanupError = error.message; }
        }, error => { report.cleanupError = error.message; });
        children.push(entry);
    };
    const stopChild = entry => {
        entry.stopRequested = true;
        fs.writeFileSync(entry.stopFile, 'stop');
    };

    const report = { engine: 'current gateway NTW3/TLS + actual Wasm + owned service process', cases: [] };
    const stopFile = path.join(output, 'gateway.stop');
    const deadline = new NetTestDeadline(120000, 'Gateway process test');
    const wait = (pending, ms, label) => bounded(pending, ms, label, deadline);
    let cancelled = false;
    const cancel = () => {
        cancelled = true;
        deadline.close();
        try { fs.writeFileSync(stopFile, 'cancel'); } catch (error) { report.cleanupError = error.message; }
    };
    process.on('SIGINT', cancel);
    process.on('SIGTERM', cancel);
    try {
        const authority = fixture.publicAuthority(args['--executable']);
        deadline.check();
        const runtime = await deadline.wait(NetInterfaceRuntime.load(require(args['--module']), {
            moduleOptions: { noInitialRun: true, wasmBinary: require('./read_wasm').readWasm(args['--module']) },
            randomSource: size => Promise.resolve(Uint8Array.from(crypto.randomBytes(size)))
        }));
        deadline.check();
        const gateway = start(args['--executable'], ['--protocol=3', '--listen=127.0.0.1', '--port=0',
            '--identity-directory=' + path.join(output, 'identity'), '--run-for-ms=60000', '--stop-file=' + stopFile],
            'gateway', output, /^GATEWAY_READY port=(\d+) pid=(\d+)\r?$/m);
        observeChild(gateway, stopFile);
        const ready = await wait(gateway.ready, 10000, 'gateway ready');
        const port = Number(ready[1]);
        assert.equal(Number(ready[2]), gateway.child.pid);
        const serviceStop = path.join(output, 'service.stop');
        deadline.check();
        const service = start(args['--executable'], ['--self-test-managed=' + ready[2],
            '--stop-file=' + serviceStop, '--run-for-ms=60000'],
            'service', output, /^MANAGED_PROBE_READY internal=0\r?$/m);
        observeChild(service, serviceStop);
        const registered = await wait(service.ready, 10000, 'service ready');
        assert.ok(registered && service.child.pid > 0);
        const storage = new Map();
        const host = { createTCPSocket: () => { deadline.check(); return new TcpSocketHost(); }, getPerformance: () => performance,
            getStorageSync: key => storage.get(key), setStorageSync: (key, value) => storage.set(key, value) };
        const client = overrides => {
            deadline.check();
            const value = createWxClient(runtime, Object.assign({ protocol: 3, serviceId: 1,
                autoReconnect: false, address: '127.0.0.1', port }, overrides), host);
            clients.push(value);
            return value;
        };
        const cases = [
            [301, 'Unavailable service fails explicitly; 32 concurrent RPCs and maximum body remain independent', async () => {
                const unavailable = client({ serviceId: 0x76543210 });
                deadline.check();
                await deadline.wait(assert.rejects(unavailable.connect(), error => error.code === -8));
                unavailable.dispose();
                const connection = client();
                deadline.check();
                await deadline.wait(connection.connect());
                assert.equal(connection.negotiated.maxRequests, 32);
                assert.equal(connection.negotiated.capabilities, 15);
                const payloads = Array.from({ length: 32 }, (_, index) => Uint8Array.of(index, 0, 255));
                const replies = await deadline.wait(Promise.all(payloads.map(bytes => {
                    deadline.check();
                    return connection.request(1, 0x7352, bytes, 5000);
                })));
                replies.forEach((bytes, index) => assert.deepEqual(bytes, payloads[index]));
                const large = new Uint8Array(1048560).fill(0x5a);
                deadline.check();
                assert.deepEqual(await deadline.wait(connection.request(1, 0x7352, large, 10000)), large);
                assert.equal(connection.requests.count(), 0);
                assert.equal(connection.ready, true);
                connection.dispose();
            }],
            [302, 'Public client cannot forge an internal parent request', async () => {
                let closed;
                const close = new Promise(resolve => { closed = resolve; });
                const connection = client({ onClose: closed });
                deadline.check();
                await deadline.wait(connection.connect());
                const payload = Uint8Array.of(78, 82, 80, 50, 0, 0, 3, 232, 0, 0, 0, 0, 0, 0, 0, 1);
                deadline.check();
                connection.sendFrame([3, 1, 1, 0, 0x7352], payload);
                await wait(close, 3000, 'forged parent rejection');
                assert.equal(connection.disposed, true);
                const healthy = client();
                deadline.check();
                await deadline.wait(healthy.connect());
                const body = Uint8Array.of(12, 0, 255, 7);
                deadline.check();
                assert.deepEqual(await deadline.wait(healthy.request(1, 0x7352, body, 5000)), body);
                healthy.dispose();
            }],
            [303, 'Authenticated management TLS without application proof expires at its deadline', async () => {
                deadline.check();
                const transport = new NetGatewayTlsSocket(port);
                sockets.push(transport);
                deadline.check();
                const socket = tls.connect({ socket: transport, servername: 'node.gateway',
                    ca: authority, rejectUnauthorized: true, minVersion: 'TLSv1.2', maxVersion: 'TLSv1.2' });
                sockets.push(socket);
                socket.on('error', () => {});
                const closed = new Promise(resolve => socket.once('close', resolve));
                const began = performance.now();
                try {
                    await wait(new Promise((resolve, reject) => {
                        socket.once('secureConnect', resolve); socket.once('error', reject);
                    }), 3000, 'independent TLS verification');
                    await wait(closed, 7000, 'management authentication deadline');
                    assert.ok(performance.now() - began >= 4500);
                } finally { socket.destroy(); }
            }],
            [304, 'Current listener rejects plaintext without downgrade', async () => {
                deadline.check();
                await plaintextRejected(port, wait, sockets);
                assert.equal(gateway.child.exitCode, null);
                assert.equal(gateway.child.signalCode, null);
                assert.equal(service.child.exitCode, null);
                assert.equal(service.child.signalCode, null);
                const healthy = client();
                await deadline.wait(healthy.connect());
                const body = Uint8Array.of(0, 255, 65, 0, 7);
                assert.deepEqual(await deadline.wait(healthy.request(1, 0x7352, body, 5000)), body);
                healthy.dispose();
            }],
            [305, 'Owned stop files release the service and CTask gateway cleanly', async () => {
                deadline.check();
                stopChild(service);
                const serviceResult = await wait(service.completed, 5000, 'service shutdown');
                assert.equal(serviceResult.code, 0);
                assert.equal(serviceResult.signal, null);
                stopChild(gateway);
                const stopped = await wait(gateway.completed, 5000, 'gateway shutdown');
                assert.equal(stopped.code, 0);
                assert.equal(stopped.signal, null);
                assert.match(stopped.stdout, /GATEWAY_STOPPED/);
            }]
        ];
        for (const [id, name, run] of cases.filter(entry => ids.includes(entry[0]))) {
            const began = performance.now();
            const result = { id, name, state: 'NOT_RUN' };
            if (!deadline.closed) {
                try { deadline.check(); await run(); deadline.check(); result.state = 'PASS'; }
                catch (error) { result.state = cancelled ? 'CANCELLED' : 'FAIL'; result.error = error.stack; }
            }
            result.durationMs = performance.now() - began;
            report.cases.push(result);
            fs.writeFileSync(args['--report'], JSON.stringify(report, null, 2));
            console.log(id, name, result.state, result.error || '');
        }
    } catch (error) {
        report.error = error.stack;
    } finally {
        deadline.close();
        for (const id of ids) if (!report.cases.some(entry => entry.id === id)) {
            report.cases.push({ id, state: 'NOT_RUN', error: report.error || 'Test cancelled' });
        }
        for (const client of clients) {
            try { client.dispose(); } catch (error) { report.cleanupError = error.message; }
        }
        for (const socket of sockets) {
            try { socket.destroy(); } catch (error) { report.cleanupError = error.message; }
        }
        // Even when case305 was not selected, request orderly shutdown and validate every actual exit.
        for (const entry of children.slice().reverse()) {
            try {
                if (entry.child.exitCode === null && entry.child.signalCode === null) stopChild(entry);
                const result = await bounded(entry.completed, 5000, 'owned process cleanup');
                verifyOwnedExit(result, entry.stopRequested);
            } catch (error) {
                report.cleanupError = error.message;
                try { entry.cancel(); } catch (cancelError) { report.cleanupError += '; ' + cancelError.message; }
            }
        }
        await Promise.all(children.map(entry => entry.completed.catch(error => { report.cleanupError = error.message; })));
        process.off('SIGINT', cancel);
        process.off('SIGTERM', cancel);
        report.passed = report.cases.filter(entry => entry.state === 'PASS').length;
        report.failed = report.cases.filter(entry => entry.state === 'FAIL').length;
        report.notRun = report.cases.filter(entry => entry.state === 'NOT_RUN').length;
        report.cancelled = report.cases.filter(entry => entry.state === 'CANCELLED').length;
        fs.writeFileSync(args['--report'], JSON.stringify(report, null, 2));
    }
    process.exitCode = cancelled || report.error || report.failed || report.notRun || report.cancelled || report.cleanupError ? 1 : 0;
}

module.exports = { verifyOwnedExit, plaintextRejected };
if (require.main === module) {
    process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack); process.exitCode = 2; });
}