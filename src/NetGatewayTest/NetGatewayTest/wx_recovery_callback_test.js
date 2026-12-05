'use strict';

// Exercise public recovery lifecycle with a deterministic host clock. No socket
// or Wasm state is fabricated: each fake attempt supplies only the host contract.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { createRequire } = require('node:module');
const tick = async () => { for (let i = 0; i < 12; ++i) await Promise.resolve(); };

async function checkReadyDisconnect() {
    const filename = path.resolve(__dirname, 'NetWxServiceClient.js');
    const module = { exports: {} }, timers = new Map();
    let serial = 0;
    vm.runInNewContext(fs.readFileSync(filename, 'utf8'), { module, require: createRequire(filename),
        Uint8Array, DataView, console, setTimeout(fn, ms) { timers.set(++serial, { fn, ms }); return serial; },
        clearTimeout(id) { timers.delete(id); }
    }, { filename });
    const attempts = [];
    let readyCalls = 0, resolution = 'pending';
    const client = new module.exports.NetWxServiceClient({
        address: '127.0.0.1', port: 5203, clock: () => 1000, runtime: { randomSource: () => new Uint8Array(4) },
        onReady(owner) { if (++readyCalls === 1) owner.fail(new Error('Disconnected during ready callback')); }
    }, options => {
        const attempt = { ready: false, disposed: false,
            connect() { this.ready = true; return Promise.resolve(); },
            fail(error) { this.ready = false; this.disposed = true; options.onClose(error); },
            dispose() { this.ready = false; this.disposed = true; }
        };
        attempts.push(attempt);
        return attempt;
    });
    try {
        const connected = client.connect().then(() => { resolution = 'ready'; }, () => { resolution = 'failed'; });
        await tick();
        assert.equal(resolution, 'pending', 'connect must not resolve for a disconnected generation');
        assert.equal(client.ready, false);
        assert.equal([...timers.values()].filter(t => t.ms === 30000).length, 1,
            'A disconnect inside onReady must retain the total recovery deadline');
        const retry = [...timers.entries()].find(([, t]) => t.ms < 30000);
        assert.ok(retry, 'Recovery must still schedule another attempt');
        timers.delete(retry[0]); retry[1].fn();
        await tick();
        await connected;
        assert.equal(resolution, 'ready');
        assert.equal(attempts.length, 2);
        assert.equal(timers.size, 0, 'Successful replacement clears all recovery timers');
    } finally { client.dispose(); }
}

// 两次失败属于同一未完成connect，晚到的旧attempt事件不能替换第三次尝试或重置总期限。
async function checkTwiceInterrupted(readyAt) {
    const filename = path.resolve(__dirname, 'NetWxServiceClient.js');
    const module = { exports: {} }, timers = new Map(), attempts = [];
    let now = 1000, serial = 0, deadlineArms = 0, settled = 0, readyCalls = 0, submissions = 0;
    vm.runInNewContext(fs.readFileSync(filename, 'utf8'), { module, require: createRequire(filename),
        Uint8Array, DataView, console,
        setTimeout(fn, ms) { if (ms === 30000) ++deadlineArms; timers.set(++serial, { fn, ms }); return serial; },
        clearTimeout(id) { timers.delete(id); }
    }, { filename });
    const client = new module.exports.NetWxServiceClient({
        address: '127.0.0.1', port: 5203, clock: () => now,
        runtime: { randomSource: () => new Uint8Array(4) },
        onReady() { ++readyCalls; }
    }, options => {
        let finish;
        const attempt = { ready: false, disposed: false,
            connect() { return new Promise(resolve => { finish = resolve; }); },
            complete() { this.ready = true; finish(); },
            fail() { this.ready = false; this.disposed = true; options.onClose(new Error('attempt interrupted')); },
            request() { ++submissions; return Promise.resolve(Uint8Array.of(17)); },
            dispose() { this.ready = false; this.disposed = true; }
        };
        attempts.push(attempt); return attempt;
    });
    try {
        let outcome = 'pending', failure;
        const first = client.connect();
        const observed = first.then(() => { ++settled; outcome = 'ready'; },
            error => { ++settled; outcome = 'failed'; failure = error; });
        for (const interruptedAt of [11000, 21000]) {
            now = interruptedAt;
            attempts[attempts.length - 1].fail();
            await tick();
            assert.equal(client.connect(), first);
            assert.equal(deadlineArms, 1, 'An interrupted attempt cannot restart the recovery budget');
            assert.equal([...timers.values()].filter(value => value.ms === 30000).length, 1);
            assert.throws(() => client.request(1, 1, Uint8Array.of(9), 1000));
            const retry = [...timers.entries()].find(([, value]) => value.ms < 30000);
            assert.ok(retry); timers.delete(retry[0]); now += retry[1].ms; retry[1].fn();
            await tick();
        }
        assert.equal(attempts.length, 3);
        // 旧promise成功和旧关闭回调均在新attempt存活期间到达。
        attempts[0].complete(); attempts[1].complete(); await tick();
        attempts[0].fail(); attempts[1].fail(); await tick();
        assert.equal(outcome, 'pending'); assert.equal(readyCalls, 0);
        assert.equal(client.current, attempts[2]); assert.equal(submissions, 0);
        now = readyAt; attempts[2].complete(); await tick(); await observed;
        assert.equal(outcome, readyAt < 31000 ? 'ready' : 'failed');
        assert.equal(settled, 1); assert.equal(readyCalls, readyAt < 31000 ? 1 : 0);
        assert.equal(deadlineArms, 1); assert.equal(timers.size, 0);
        if (readyAt < 31000) {
            assert.deepEqual(Array.from(await client.request(1, 1, Uint8Array.of(17), 1000)), [17]);
            assert.equal(submissions, 1, 'Only the explicitly submitted new request reaches the replacement');
        } else {
            assert.match(failure.message, /恢复连接超时/);
            assert.equal(submissions, 0); assert.equal(client.disposed, true);
        }
        attempts[0].fail(); attempts[1].fail(); await tick();
        assert.equal(settled, 1); assert.equal(attempts.length, 3);
    } finally { client.dispose(); }
}

// 独立固定时刻预期：定时器不执行，实际控制器必须自行拒绝迟到成功。
async function checkDeadline(readyAt, afterCallback) {
    const filename = path.resolve(__dirname, 'NetWxServiceClient.js');
    const module = { exports: {} }, timers = new Map();
    let now = 1000, serial = 0, readyCalls = 0, finish;
    vm.runInNewContext(fs.readFileSync(filename, 'utf8'), { module, require: createRequire(filename),
        Uint8Array, DataView, console,
        setTimeout(fn, ms) { timers.set(++serial, { fn, ms }); return serial; },
        clearTimeout(id) { timers.delete(id); }
    }, { filename });
    const client = new module.exports.NetWxServiceClient({
        address: '127.0.0.1', port: 5203, clock: () => now,
        runtime: { randomSource: () => new Uint8Array(4) },
        onReady() { ++readyCalls; now = afterCallback; }
    }, () => ({
        ready: false, disposed: false,
        connect() { return new Promise(resolve => { finish = () => { this.ready = true; resolve(); }; }); },
        dispose() { this.ready = false; this.disposed = true; }
    }));
    try {
        let outcome = 'pending';
        const first = client.connect();
        const pending = first.then(() => { outcome = 'ready'; }, () => { outcome = 'failed'; });
        now = readyAt;
        finish();
        const repeated = client.connect();
        repeated.catch(() => {});
        assert.equal(repeated, first, 'Queued ready microtask cannot bypass the original recovery promise');
        await tick();
        await pending;
        const expected = readyAt < 31000 && afterCallback < 31000 ? 'ready' : 'failed';
        assert.equal(outcome, expected, 'Strict original recovery deadline across readiness callbacks');
        assert.equal(readyCalls, readyAt < 31000 ? 1 : 0, 'Late generation cannot notify readiness');
        assert.equal(client.disposed, expected === 'failed');
        assert.equal(timers.size, 0, 'Every terminal path clears its timers');
    } finally { client.dispose(); }
}


async function checkEncodedBudget(entry) {
    const { NetInterfaceRuntime } = require('./NetInterfaceRuntime');
    const { NetInterfaceRequests } = require('./NetInterfaceRequests');
    const { NetWxClient } = require('./NetWxClient');
    const runtime = await NetInterfaceRuntime.load(require(entry), {
        randomSource: size => require('node:crypto').randomBytes(size),
        moduleOptions: { wasmBinary: require('./read_wasm').readWasm(entry) }
    });
    for (const afterEncoding of [1099, 1100, 1101]) {
        let now = 1000, sent = 0;
        const client = new NetWxClient({ clock: () => now });
        const requests = new NetInterfaceRequests(runtime, 4);
        client.ready = true;
        client.requests = requests;
        const body = Uint8Array.from({ length: 4096 }, (_, index) => index & 255);
        const encode = requests.encode.bind(requests);
        requests.encode = (budget, payload) => {
            const encoded = encode(budget, payload);
            now = afterEncoding;
            return encoded;
        };
        client.sendFrame = (fields, bytes) => {
            ++sent;
            assert.deepEqual(fields.slice(0, 2), [3, 1]);
            assert.equal(new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength).getUint32(4, false),
                1100 - afterEncoding, 'Actual native envelope must deduct encoding/copy time');
            assert.deepEqual(Array.from(bytes.subarray(16)), Array.from(body));
            assert.ok(bytes.subarray(8, 16).every(byte => byte === 0), 'Root request retains zero parent');
        };
        try {
            const pending = client.request(1, 7, body, 100);
            pending.catch(() => {});
            if (afterEncoding < 1100) {
                assert.equal(sent, 1);
                const record = { 4: pending.requestId[0], 5: pending.requestId[1] };
                requests.cancel(record);
                client.finishRequest(record, null, body);
                assert.deepEqual(Array.from(await pending), Array.from(body));
            } else {
                await assert.rejects(pending, error => error.code === -9);
                assert.equal(sent, 0, 'Expired encoding cannot submit a business frame');
            }
            assert.equal(client.callbacks.size, 0);
            assert.equal(requests.count(), 0, 'Every terminal path retires its real C++ request record');
        } finally {
            requests.dispose();
        }
    }
    console.log('PASS three actual Wasm RPC encoding deadline boundaries');
}



// 使用实际 Wasm 请求表及信封解析；时间由 TLS 交付边界或真实解析返回后推进。
async function checkResponseBudget(entry) {
    const { NetInterfaceRuntime } = require('./NetInterfaceRuntime');
    const { NetInterfaceRequests } = require('./NetInterfaceRequests');
    const { NetWxClient } = require('./NetWxClient');
    const runtime = await NetInterfaceRuntime.load(require(entry), {
        randomSource: size => require('node:crypto').randomBytes(size),
        moduleOptions: { wasmBinary: require('./read_wasm').readWasm(entry) }
    });
    let failures = 0;
    for (const phase of ['delivery', 'parse']) for (const at of [1099, 1100, 1101]) {
        let now = 1000, sent;
        const client = new NetWxClient({ clock: () => now });
        const requests = new NetInterfaceRequests(runtime, 4, () => now);
        const module = runtime.module, scratch = module._malloc(64);
        const originalParse = module._netTestInterfaceRpcParse;
        client.ready = true; client.requests = requests;
        client.sendFrame = fields => { sent = fields; };
        try {
            const pending = client.request(1, 7, new Uint8Array(0), 100);
            pending.catch(() => {});
            assert.equal(module._netTestInterfaceRpcEncode(4, 0, 0, 0, 0, 0, scratch, 16, scratch + 32), 0);
            const payload = module.HEAPU8.slice(scratch, scratch + 16);
            const frame = { kind: 4, product: 1, requestLow: sent[2], requestHigh: sent[3], type: 7, payload };
            if (phase === 'delivery') now = at;
            else module._netTestInterfaceRpcParse = (...args) => {
                const result = originalParse(...args); now = at; return result;
            };
            client.acceptBusiness(frame, 1000);
            let outcome = 0;
            await pending.catch(error => { outcome = error.code; });
            const passed = outcome === (at >= 1100 ? -9 : 0) && requests.count() === 0 && client.callbacks.size === 0;
            console.log('RESPONSE_BUDGET', phase, at, outcome, passed ? 'PASS' : 'FAIL');
            if (!passed) ++failures;
        } finally {
            module._netTestInterfaceRpcParse = originalParse;
            module._free(scratch); requests.dispose();
        }
    }
    assert.equal(failures, 0, 'Response delivery and parse must use the original deadline at completion');
}

async function checkStartupBudget(phase, at) {
    const filename = path.resolve(__dirname, 'NetWxClient.js');
    const module = { exports: {} }, timers = new Map();
    let now = 1000, serial = 0, sessions = 0, sockets = 0, destroyed = 0, closed = 0;
    vm.runInNewContext(fs.readFileSync(filename, 'utf8'), { module, require: createRequire(filename),
        Uint8Array, DataView, console,
        setTimeout(fn, ms) { timers.set(++serial, { fn, ms }); return serial; },
        clearTimeout(id) { timers.delete(id); }
    }, { filename });
    const session = { destroy() { ++destroyed; } };
    const client = new module.exports.NetWxClient({
        port: 5203, clock: () => now,
        runtime: { async prepare() { if (phase === 'prepare') now = at; },
            createSession() { ++sessions; if (phase === 'session') now = at; return session; } },
        async loadDevice() { if (phase === 'device') now = at; return new Uint8Array(16).fill(1); },
        createSocket() { ++sockets; return {
            onConnect() {}, onMessage() {}, onError() {}, onClose() {},
            connect() {}, close() { ++closed; }
        }; }
    });
    try {
        let failure;
        const settled = client.connect().catch(error => { failure = error; });
        await tick();
        const late = at >= 11000;
        assert.equal(sessions, !late || phase === 'session' ? 1 : 0,
            'Original startup budget includes async module and device preparation');
        assert.equal(sockets, late ? 0 : 1, 'Expired session construction cannot dial a socket');
        if (late) assert.match(failure && failure.message || '', /连接超时/);
        client.dispose();
        await settled;
        assert.equal(timers.size, 0);
        assert.equal(destroyed, sessions);
        assert.equal(closed, sockets);
    } finally { client.dispose(); }
}

async function run() {
    const rows = [];
    const complete = () => rows.push({ id: rows.length + 1, state: 'PASS' });
    await checkReadyDisconnect(); complete();
    for (const at of [30999, 31000, 31001]) { await checkTwiceInterrupted(at); complete(); }
    for (const phase of ['prepare', 'device', 'session'])
        for (const at of [10999, 11000, 11001]) { await checkStartupBudget(phase, at); complete(); }
    for (const time of [30999, 31000, 31001]) {
        await checkDeadline(time, time); complete();
        await checkDeadline(30998, time); complete();
    }
    const moduleOption = process.argv.slice(2).find(value => value.startsWith('--module='));
    if (moduleOption) {
        await checkEncodedBudget(path.resolve(moduleOption.slice(9))); complete();
        await checkResponseBudget(path.resolve(moduleOption.slice(9))); complete();
    }
    return { suite: 'recovery-callback', complete: true, rows };
}
process.exitCode = 125;
run().then(report => { console.log('NET_TEST_REPORT ' + JSON.stringify(report)); process.exitCode = 0; })
    .catch(error => { console.error(error.stack || error); process.exitCode = 1; });