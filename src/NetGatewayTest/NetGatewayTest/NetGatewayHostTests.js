'use strict';

// 实际NetPeer模块、宿主ABI及缓冲池；Socket替身不伪造TLS成功，不代表微信实机验证。
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const vm = require('node:vm');
const { createRequire } = require('node:module');
const { performance } = require('node:perf_hooks');
const { readWasm } = require('./read_wasm');

async function checkModule(entry) {
    const factory = require(entry);
    const bits = factory.sdk.bits;
    let table;
    const module = await factory({
        wasmApi: WebAssembly,
        instantiateWasm(imports, receive) {
            const compiled = new WebAssembly.Module(readWasm(entry));
            const instance = new WebAssembly.Instance(compiled, imports);
            table = Object.values(instance.exports).find(value => value instanceof WebAssembly.Table);
            receive(instance, compiled);
            return instance.exports;
        }
    });
    let checks = 0;
    const check = (condition, label) => { ++checks; assert.ok(condition, label); };
    const equal = (actual, expected, label) => { ++checks; assert.deepEqual(actual, expected, label); };
    const slots = [], pending = [];
    let holdWrites = false;
    const runtime = await module.NetPeerRuntime.create({
        randomSource: size => crypto.randomFillSync(new Uint8Array(size)),
        hostBufferPools: { inputBytes: 2 * 1048576, outputBytes: 131072 },
        createSocket(events) {
            const slot = { events, writes: [], address: null, disposed: false, id: runtime.nextHost };
            slots.push(slot);
            return {
                connect(address, port) { slot.address = { address, port }; },
                write(bytes) {
                    slot.writes.push(bytes.slice());
                    if (holdWrites) return new Promise((resolve, reject) => pending.push({ resolve, reject, bytes }));
                },
                close() { events.onClose(0); },
                dispose() { slot.disposed = true; }
            };
        }
    });
    check(table && (bits === 32 || bits === 64), 'actual callback table and pointer ABI');
    equal(module._netPeerPointerBytes(), bits / 8);
    const pointer = value => bits === 64 ? BigInt(value) : Number(value);
    const readPointer = address => {
        const view = new DataView(module.HEAPU8.buffer);
        return bits === 64 ? Number(view.getBigUint64(address, true)) : view.getUint32(address, true);
    };
    const callback = name => table.get(pointer(readPointer(runtime.memory + module.netPeerABI.offsets['host_' + name])));
    const liveBytes = pool => pool.reserved - pool.free.reduce((count, blocks, index) => count + blocks.length * pool.classes[index], 0);
    const closed = [];
    let callbackFailure;
    let sender;
    const listener = {
        onSessionReady() { callbackFailure = new Error('Raw fixture fabricated TLS readiness'); },
        onSessionResult() { callbackFailure = new Error('No business request was admitted'); },
        onSessionFrame() { callbackFailure = new Error('Unauthenticated application frame'); },
        onSessionClosed(generation, reason) {
            try { equal(sender.releaseGateway(), -7, 'reentrant destroy must be rejected'); }
            catch (error) { callbackFailure = error; }
            closed.push({ generation, reason });
        }
    };
    sender = runtime.createSender(listener);
    const options = { address: '127.0.0.1', port: 14230, platform: 3, device: new Uint8Array(16).fill(0x31), timeoutMs: 1000 };
    const scratch = Number(module._malloc(32768));
    check(scratch > 0, 'owned scratch');
    try {
        equal(sender.prepareGateway(), 0);
        equal(sender.prepareGateway(), 0);
        equal(runtime.clients, 1, 'idempotent prepare');
        equal(sender.connectServiceGateway(0, options), -1);
        equal(sender.connectServiceGateway(0x80000000, options), -1);
        equal(sender.gatewayGeneration(), 0n);
        for (let platform = 1; platform <= 3; ++platform) {
            equal(sender.connectServiceGateway(101, { ...options, platform }), 0);
            equal(sender.gatewayGeneration(), BigInt(platform));
            if (platform === 2) {
                for (const invalid of ['-10', 1.5, 2147483648, -2147483649, {}]) {
                    sender.closeGateway(invalid);
                    equal(sender.lastGatewayError(), -1, 'invalid close reason');
                    equal(closed.length, platform - 1, 'invalid close leaves the connection owned');
                }
            }
            sender.closeGateway(-10);
            equal(sender.lastGatewayError(), platform === 2 ? -1 : 0, 'valid close preserves the last diagnostic');
            equal(sender.pollGateway(), false);
            equal(closed[platform - 1], { generation: BigInt(platform), reason: -10 });
        }
        equal(slots.length, 0, 'close before poll must not create a socket');
        equal(sender.configureCompression([17, 18]), 0);
        equal(runtime.configureGateways(sender, '127.0.0.1:14230'), 0);
        equal(sender.connectServiceGateway(101, { ...options, device: new Uint8Array(17) }), -1);
        equal(sender.cancelRequest(9007199254740993), -1, 'unsafe Number cannot become uint64');
        equal(sender.cancelRequest(9007199254740993n), -8, 'exact BigInt identifies an unregistered request');
        equal(sender.beginRequest(101, 17, 1000).requestId, 0n);
        const oldMemory = module.HEAPU8.buffer;
        const growth = Number(module._malloc(40 * 1048576));
        check(growth > 0 && module.HEAPU8.buffer !== oldMemory, 'actual memory growth');
        equal(sender.gatewayGeneration(), 3n, 'growth preserves native lifecycle');
        module._free(growth);
        equal(runtime.copyRandom(scratch, 32), 0);
        check(module.HEAPU8.subarray(scratch, scratch + 32).some(value => value !== 0), 'strong entropy bytes');
        equal(sender.connectServiceGateway(101, options), 0);
        sender.pollGateway();
        check(slots.length > 0, 'lazy poll creates actual transport hosts');
        const slot = slots.find(value => value.address !== null);
        check(slot, 'one transport actually starts connecting');
        equal(slot.address, { address: '127.0.0.1', port: 14230 });
        slot.events.onConnect();
        for (let count = 0; count < 8; ++count) sender.pollGateway();
        check(slot.writes.length > 0 && Buffer.from(slot.writes[0].subarray(0, 4)).toString('ascii') === 'NTW3', 'native framing reaches raw host');
        equal(Array.from(slot.writes[0].subarray(4, 6)), [3, 1]);
        const host = runtime.hosts.get(slot.id);
        check(host, 'raw ABI probe targets this exact socket instance');
        holdWrites = true;
        module.HEAPU8.fill(0x6d, scratch, scratch + 32768);
        for (let count = 0; count < 4; ++count) equal(callback('write')(pointer(host.id), 1n, pointer(scratch), 32768), 0);
        equal(callback('write')(pointer(host.id), 1n, pointer(scratch), 32768), 1, 'explicit pool exhausted');
        equal(liveBytes(runtime.outputPool), 131072);
        module.HEAPU8.fill(0, scratch, scratch + 32768);
        check(pending.every(item => item.bytes.every(value => value === 0x6d)), 'copied bytes remain valid until network completion');
        pending[0].resolve();
        await Promise.resolve();
        equal(liveBytes(runtime.outputPool), 98304, 'one completion returns one pool block');
        equal(callback('write')(pointer(host.id), 1n, pointer(scratch), 32768), 0, 'space is reusable');
        // 超过显式输入池只关闭该宿主；不再把旧固定消息个数当成容量规则。
        slot.events.onData(new Uint8Array(2 * 1048576 + 1));
        check(liveBytes(runtime.inputPool) <= 2 * 1048576 && host.fault === -3, 'input pool exhaustion');
        for (let count = 0; count < 8; ++count) sender.pollGateway();
        equal(liveBytes(runtime.inputPool), 0, 'failure returns partial allocations');
        check(!sender.gatewayReady(), 'unauthenticated host cannot become ready');
        sender.closeGateway(-10);
        for (let count = 0; count < 8; ++count) sender.pollGateway();
        equal(sender.releaseGateway(), 0);
        equal(runtime.clients, 0);
        equal(runtime.hosts.size, 0);
        check(slot.disposed, 'raw host disposal');
        equal(liveBytes(runtime.outputPool), 131072, 'close must retain buffers borrowed by unfinished writes');
        // 未完成写跨越真实Wasm增长和新宿主代次：借用归旧写所有，迟到拒绝不得污染新宿主。
        const borrowed = pending.slice(1).map(item => item.bytes.slice());
        const beforePendingGrowth = module.HEAPU8.buffer;
        const pendingGrowth = Number(module._malloc(module.HEAPU8.length + 65536));
        check(pendingGrowth > 0 && module.HEAPU8.buffer !== beforePendingGrowth,
            'actual memory growth while old writes are pending');
        try {
            pending.slice(1).forEach((item, index) => equal(item.bytes, borrowed[index], 'growth preserves exact pending borrow'));
            pending[1].resolve();
            await Promise.resolve();
            equal(liveBytes(runtime.outputPool), 98304);
            holdWrites = false;
            const beforeNewSlots = slots.length, beforeNewClosed = closed.length;
            equal(sender.prepareGateway(), 0);
            equal(sender.connectServiceGateway(101, options), 0);
            sender.pollGateway();
            const next = slots.slice(beforeNewSlots).find(value => value.address !== null);
            check(next && next.id !== slot.id, 'new connection owns a distinct actual host');
            next.events.onConnect();
            for (let count = 0; count < 8; ++count) sender.pollGateway();
            const nextHost = runtime.hosts.get(next.id);
            check(nextHost && !next.disposed && next.writes.length > 0, 'new raw host progresses while old writes remain borrowed');
            for (let index = 2; index < pending.length; ++index) {
                if (index % 2) pending[index].resolve();
                else pending[index].reject(new Error('controlled old-generation write rejection'));
            }
            await new Promise(resolve => setImmediate(resolve));
            equal(liveBytes(runtime.outputPool), 0, 'all old resolve/reject paths return their own blocks');
            check(pending.every(item => item.bytes.every(value => value === 0)), 'all settled old buffers are wiped');
            equal(closed.length, beforeNewClosed, 'old rejection cannot close new session');
            check(runtime.hosts.get(next.id) === nextHost && !next.disposed && !nextHost.fault,
                'old rejection cannot mutate new host');
            next.events.onData(Uint8Array.of(0x4e, 0x54, 0x57));
            for (let count = 0; count < 8; ++count) sender.pollGateway();
            check(runtime.hosts.has(next.id) && !next.disposed, 'new valid partial header remains owned after old completion');
            sender.closeGateway(-10);
            for (let count = 0; count < 8; ++count) sender.pollGateway();
            equal(sender.releaseGateway(), 0);
            equal(runtime.hosts.size, 0); equal(runtime.clients, 0);
        } finally {
            module._free(pendingGrowth);
        }
        slot.events.onConnect(); slot.events.onData(new Uint8Array(2097153)); slot.events.onClose(-99);
        equal(runtime.hosts.size, 0, 'stale callbacks cannot resurrect a host');
        equal(liveBytes(runtime.inputPool), 0);
        equal(callback('write')(pointer(host.id), 1n, pointer(scratch), 32), -1, 'stale raw host cannot send');
        equal(callback('destroy')(pointer(host.id)), 0, 'repeated host cleanup is idempotent');
        check(!callbackFailure, callbackFailure && callbackFailure.stack);
    } finally {
        for (const item of pending) item.resolve();
        await Promise.resolve();
        sender.closeGateway(0);
        for (let count = 0; count < 8; ++count) sender.pollGateway();
        sender.releaseGateway();
        module.HEAPU8.fill(0, scratch, scratch + 32768); module._free(scratch);
    }
    // 完整坏帧必须进入真实解析路径并终止连接，不能用未收齐的八字节冒充拒绝测试。
    const oldSlots = slots.length;
    try {
        equal(sender.prepareGateway(), 0);
        equal(sender.connectServiceGateway(101, options), 0);
        sender.pollGateway();
        const malformed = slots.slice(oldSlots).find(value => value.address !== null);
        check(malformed, 'malformed input owns a fresh connection');
        malformed.events.onConnect();
        for (let count = 0; count < 8; ++count) sender.pollGateway();
        malformed.events.onData(new Uint8Array([0x4e, 0x54, 0x57]));
        for (let count = 0; count < 8; ++count) sender.pollGateway();
        check(!malformed.disposed && runtime.hosts.has(malformed.id), 'partial valid prefix waits for more bytes');
        malformed.events.onData(new Uint8Array(21).fill(0x58));
        for (let count = 0; count < 16; ++count) sender.pollGateway();
        // 发现连接故障允许后续换入口；这里判定损坏的实际Socket被释放，而不是要求整个客户端退出。
        check(!sender.gatewayReady() && malformed.disposed && !runtime.hosts.has(malformed.id),
            'complete invalid wire header closes the exact unauthenticated socket');
        check(!callbackFailure, callbackFailure && callbackFailure.stack);
    } finally {
        sender.closeGateway(0);
        for (let count = 0; count < 8; ++count) sender.pollGateway();
        equal(sender.releaseGateway(), 0);
        check(runtime.clients === 0 && runtime.hosts.size === 0 && liveBytes(runtime.inputPool) === 0);
    }
    // 平台转接不自设20连接上限；实际平台拒绝仍由原调用结果表达。
    const wxSockets = [];
    const wx = {
        getRandomValues(options) { options.success({ randomValues: new Uint8Array(options.length).fill(0x73).buffer }); },
        createTCPSocket() {
            const value = { callbacks: {}, onConnect(f) { this.callbacks.connect = f; }, onMessage(f) { this.callbacks.data = f; },
                onError(f) { this.callbacks.error = f; }, onClose(f) { this.callbacks.close = f; },
                offConnect() {}, offMessage() {}, offError() {}, offClose() {}, connect() {}, write() {}, close() {} };
            wxSockets.push(value); return value;
        }
    };
    const first = module.NetPeerRuntime.wxOptions(wx), second = module.NetPeerRuntime.wxOptions(wx);
    let events = 0;
    const callbacks = { onConnect() { ++events; }, onData() { ++events; }, onError() { ++events; }, onClose() { ++events; } };
    for (let count = 0; count < 21; ++count) {
        const socket = (count % 2 ? first : second).createSocket(callbacks);
        const raw = wxSockets[count];
        raw.callbacks.connect(); socket.dispose();
        raw.callbacks.connect(); raw.callbacks.data({ message: new Uint8Array(1).buffer }); raw.callbacks.close(); raw.callbacks.error({});
    }
    equal(wxSockets.length, 21);
    equal(events, 21, 'disposed platform callbacks are inert');
    equal(await first.randomSource(32), new Uint8Array(32).fill(0x73));
    const rejectedModule = await factory({ wasmBinary: readWasm(entry) });
    await assert.rejects(rejectedModule.NetPeerRuntime.create({ randomSource: () => new Uint8Array(8191), createSocket() {} }), /short buffer/);
    ++checks;
    // 平台时钟通过模块参数借用；不向宿主全局写入performance，也不使用可回拨的Date.now。
    // The generated Node module still needs its real CommonJS loader and timers;
    // keep these independent of the deliberately absent global performance object.
    const sandbox = { module: { exports: {} }, WebAssembly, console,
        require: createRequire(entry), __filename: entry, __dirname: path.dirname(entry),
        process: { argv: [process.execPath, entry], exitCode: 0 }, setTimeout, clearTimeout };
    sandbox.exports = sandbox.module.exports;
    vm.runInNewContext(fs.readFileSync(entry, 'utf8'), sandbox, { filename: 'NetPeer-without-global-clock.js' });
    check(sandbox.performance === undefined && typeof sandbox.module.exports === 'function', 'clock-free host loader');
    let clockCalls = 0;
    const platformClock = Object.freeze({ now() { ++clockCalls; return performance.now(); } });
    const isolated = await sandbox.module.exports({ wasmBinary: readWasm(entry), wasmApi: WebAssembly, performance: platformClock });
    check(isolated.netPeerABI.pointerBytes === bits / 8 && sandbox.performance === undefined, 'clock-free module instance');
    const isolatedRuntime = await isolated.NetPeerRuntime.create({
        randomSource: size => crypto.randomFillSync(vm.runInContext('new Uint8Array(' + size + ')', sandbox)),
        createSocket(events) {
            return { connect() { events.onConnect(); }, write() {}, close() { events.onClose(0); }, dispose() {} };
        }
    });
    let isolatedClosed = 0;
    let isolatedUnexpected = false;
    const isolatedSender = isolatedRuntime.createSender({
        onSessionReady() { isolatedUnexpected = true; },
        onSessionResult() { isolatedUnexpected = true; },
        onSessionFrame() { isolatedUnexpected = true; },
        onSessionClosed() { ++isolatedClosed; }
    });
    const clockCallsBeforeLifecycle = clockCalls;
    try {
        equal(isolatedSender.prepareGateway(), 0);
        equal(isolatedSender.connectServiceGateway(101, { ...options,
            device: vm.runInContext('new Uint8Array(16).fill(0x31)', sandbox) }), 0);
        isolatedSender.pollGateway();
        isolatedSender.closeGateway(0);
        for (let count = 0; count < 8; ++count) isolatedSender.pollGateway();
        equal(isolatedClosed, 1, 'native lifecycle runs without a global clock object');
    } finally {
        isolatedSender.closeGateway(0);
        for (let count = 0; count < 8; ++count) isolatedSender.pollGateway();
        equal(isolatedSender.releaseGateway(), 0);
    }
    check(isolatedRuntime.clients === 0 && isolatedRuntime.hosts.size === 0 && sandbox.performance === undefined);
    check(clockCalls > clockCallsBeforeLifecycle, 'native lifecycle actually uses the injected monotonic clock');
    equal(sandbox.process.exitCode, 0, 'isolated CommonJS module did not request a failing process exit');
    check(!isolatedUnexpected, 'raw clock fixture cannot synthesize authenticated callbacks');
    return { pass: true, bits, checks, scope: 'raw-host pool, lifecycle and ABI; no TLS-ready or official-device claim' };
}


/** 使用实际Wasm宿主表，仅隔离时钟与timer调度，观察原生回调调用及其原因。 */
async function checkDrainCutoffs(entry, rows) {
    let now = 1000, nextTimer = 0;
    const timers = new Map(), slots = [];
    const sandbox = { module: { exports: {} }, WebAssembly, console,
        require: createRequire(entry), __filename: entry, __dirname: path.dirname(entry),
        process: { argv: [process.execPath, entry], exitCode: 0 },
        setTimeout(fn) { const id = ++nextTimer; timers.set(id, fn); return id; },
        clearTimeout(id) { timers.delete(id); } };
    sandbox.exports = sandbox.module.exports;
    vm.runInNewContext(fs.readFileSync(entry, 'utf8'), sandbox, { filename: 'NetPeer-drain-clock.js' });
    let table, currentHost = null, dataCalls = 0, closeCalls = 0, closeReason = null, callbackAdvance = null;
    const module = await sandbox.module.exports({
        wasmApi: WebAssembly, performance: Object.freeze({ now() { return now; } }),
        instantiateWasm(imports, receive) {
            const compiled = new WebAssembly.Module(readWasm(entry));
            const instance = new WebAssembly.Instance(compiled, imports);
            table = Object.values(instance.exports).find(value => value instanceof WebAssembly.Table);
            const get = table.get.bind(table);
            // 包装真实回调只记录观测值，仍将每次调用原样转发至当前Wasm实例。
            table.get = function(index) {
                const fn = get(index);
                return function(...args) {
                    if (currentHost && Number(index) === Number(currentHost.data)) {
                        ++dataCalls;
                        if (dataCalls === 1 && callbackAdvance !== null) now = callbackAdvance;
                    }
                    if (currentHost && Number(index) === Number(currentHost.closed)) {
                        ++closeCalls; closeReason = args[2];
                    }
                    return fn(...args);
                };
            };
            receive(instance, compiled); return instance.exports;
        }
    });
    const bits = module.netPeerABI.pointerBytes * 8;
    const pointer = value => bits === 64 ? BigInt(value) : Number(value);
    const runtime = await module.NetPeerRuntime.create({
        hostDrainTimeoutMs: 100,
        randomSource: size => crypto.randomFillSync(vm.runInContext('new Uint8Array(' + size + ')', sandbox)),
        createSocket(events) {
            const slot = { events, disposed: false }; slots.push(slot);
            return { connect() {}, write() {}, close() { events.onClose(0); }, dispose() { slot.disposed = true; } };
        }
    });
    const callback = name => {
        const view = new DataView(module.HEAPU8.buffer);
        const at = runtime.memory + module.netPeerABI.offsets['host_' + name];
        const index = bits === 64 ? Number(view.getBigUint64(at, true)) : view.getUint32(at, true);
        return table.get(pointer(index));
    };
    let cases = 0, failures = 0;
    for (const mode of ['late-timer', 'fired-timer', 'data-callback']) {
        for (const boundary of [-1, 0, 1]) {
            if (mode === 'fired-timer' && boundary < 0) continue;
            for (const reason of [0, -7]) {
                now = 1000 + cases * 1000;
                const begin = now;
                dataCalls = 0; closeCalls = 0; closeReason = null; callbackAdvance = null;
                const previousFailures = failures;
                let invalidReady = false;
                const sender = runtime.createSender({
                    onSessionReady() { invalidReady = true; }, onSessionResult() { invalidReady = true; },
                    onSessionFrame() { invalidReady = true; }, onSessionClosed() {}
                });
                let host, slot;
                try {
                    assert.equal(sender.prepareGateway(), 0);
                    assert.equal(sender.connectServiceGateway(101, { address: '127.0.0.1', port: 14230, platform: 3,
                        device: vm.runInContext('new Uint8Array(16).fill(0x31)', sandbox), timeoutMs: 1000 }), 0);
                    sender.pollGateway();
                    slot = slots[slots.length - 1];
                    host = runtime.hosts.get(runtime.nextHost); currentHost = host;
                    assert.ok(host && slot);
                    slot.events.onConnect();
                    assert.equal(callback('poll')(pointer(host.id)), 1);
                    assert.equal(callback('pauseRead')(pointer(host.id), 1n, 1), 0);
                    slot.events.onData(vm.runInContext('new Uint8Array(20000).fill(0x52)', sandbox));
                    slot.events.onClose(reason);
                    assert.equal(callback('poll')(pointer(host.id)), 1);
                    assert.equal(dataCalls, 0);
                    now = mode === 'data-callback' ? begin + 99 : begin + 100 + boundary;
                    if (mode === 'data-callback') callbackAdvance = begin + 100 + boundary;
                    if (mode === 'fired-timer') {
                        for (const fn of [...timers.values()]) fn();
                    }
                    assert.equal(callback('pauseRead')(pointer(host.id), 1n, 0), 0);
                    callback('poll')(pointer(host.id));
                    const expectedData = boundary < 0 ? 2 : mode === 'data-callback' ? 1 : 0;
                    const expectedReason = boundary < 0 ? reason : reason || -6;
                    const passed = dataCalls === expectedData && closeCalls === 1 && closeReason === expectedReason && !invalidReady;
                    console.log(JSON.stringify({ test: 'host-drain', bits, mode, boundary, reason,
                        dataCalls, expectedData, closeCalls, closeReason, expectedReason, passed }));
                    if (!passed) ++failures;
                } finally {
                    currentHost = null; callbackAdvance = null;
                    sender.closeGateway(-10);
                    for (let i = 0; i < 8; ++i) sender.pollGateway();
                    assert.equal(sender.releaseGateway(), 0);
                    assert.equal(runtime.hosts.size, 0);
                    assert.ok(slot && slot.disposed);
                    assert.equal(timers.size, 0);
                }
                rows.push({ id: 'drain:' + mode + ':' + boundary + ':' + reason, state: failures === previousFailures ? 'PASS' : 'FAIL' });
                ++cases;
            }
        }
    }
    assert.equal(failures, 0, 'EOF drain must not resume or continue after its fixed cutoff');
    return cases;
}

async function main() {
    const [entry, report] = process.argv.slice(2);
    assert.equal(process.argv.length, 4);
    assert.ok(path.isAbsolute(entry) && path.isAbsolute(report) && !fs.existsSync(report));
    const result = await checkModule(entry);
    result.suite = 'peer-host';
    result.complete = false;
    result.rows = [{ id: 'raw-host-lifecycle', state: 'PASS' }];
    result.drainCases = await checkDrainCutoffs(entry, result.rows);
    result.complete = true;
    fs.writeFileSync(report, JSON.stringify(result, null, 2), { flag: 'wx' });
    console.log(JSON.stringify(result));
}

process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 1; });