'use strict';

// Offline regression tests execute the real test adapters/entrypoints with owned in-memory hosts.
// Dependencies cannot fall through to real network or product hosts. The pending-entry check
// owns a Node subprocess with no filesystem writes or network activity.
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const crypto = require('node:crypto');
const assert = require('node:assert/strict');
const { EventEmitter } = require('node:events');
const root = process.argv[2] && !process.argv[2].startsWith('--') ? path.resolve(process.argv[2]) : __dirname;
const rows = [];
const source = name => fs.readFileSync(path.join(root, name), 'utf8').replace(/^\uFEFF/, '').replace(/\r\n/g, '\n');

function load(name, dependencies, globals = {}, tail = '') {
    const module = { exports: {} };
    const require = key => {
        assert.ok(Object.hasOwn(dependencies, key), 'Uncontrolled dependency: ' + key);
        if (dependencies[key] instanceof Error) throw dependencies[key];
        return dependencies[key];
    };
    let text = source(name);
    if (name === 'channel_capacity_process_test.js') text = text.replace(
        /^process[.]exitCode = 125; main\(\)[^\n]*$/m, '');
    vm.runInNewContext(text + '\n' + tail, Object.assign({ module, require, __dirname: root,
        Buffer, Uint8Array, ArrayBuffer, AbortController, setTimeout, clearTimeout,
        console: { log() {}, error() {} } }, globals), { filename: name });
    return module.exports;
}

async function test(name, action) {
    let timer;
    try {
        await Promise.race([Promise.resolve().then(action), new Promise((_resolve, reject) => {
            timer = setTimeout(() => reject(Error('Offline case did not settle: ' + name)), 2000);
        })]);
        rows.push({ name, state: 'PASS' });
    }
    catch (error) { rows.push({ name, state: 'FAIL', error: String(error.stack || error) }); }
    finally { clearTimeout(timer); }
}

function serviceIdentityCase() {
    const { serviceIdentity } = load('client_recovery_process_test.js', {
        fs: {}, path, assert: { strict: assert }, crypto, perf_hooks: {},
        './NetTestDeadline': {}, './local_link_gateway_process_test': {}, './NetInterfaceRuntime': {},
        './NetInterfaceDirectory': {}, './NetWxClient': {}, './service_gateway_process_test': {}
    });
    const ready = (pid, birth) => ['', String(pid), birth];
    const first = serviceIdentity(7, ready(7, '9007199254740992'));
    serviceIdentity(7, ready(7, '9007199254740993'), first);
    serviceIdentity(8, ready(8, first.birth), first);
    assert.throws(() => serviceIdentity(7, ready(7, first.birth), first), /new process identity/);
    assert.throws(() => serviceIdentity(7, ready(8, first.birth)), /owned service child/);
    assert.throws(() => serviceIdentity(7, ready(7, '0')), /nonzero process birth/);
}

function fixtureCases() {
    let spawns = 0;
    let marker = 'Test';
    const fixture = load('NetGatewayFixture.js', {
        'node:crypto': crypto, 'node:path': path, 'node:fs': { statSync: () => ({ size: 1, mtimeMs: 1 }) },
        'node:child_process': { spawnSync(_file, args) {
            assert.deepEqual(Array.from(args), ['--fixture-selfcheck']); ++spawns;
            return { status: 0, stdout: 'NET_GATEWAY_ISOLATED_FIXTURE ' + marker };
        } }
    }, { process: { env: {}, platform: process.platform, once() {} } });
    for (const name of ['NetGatewayTestNode', 'NetGatewayTestNode.exe', 'NetGatewayTestClient', 'NetGatewayTestClient.exe']) fixture.verify(path.join(root, name));
    assert.equal(spawns, 4);
    assert.throws(() => fixture.verify(path.join(root, 'NetGatewayTestNodeInjected.exe')));
    marker = 'Server';
    assert.throws(() => fixture.verify(path.join(root, 'other/NetGatewayTestClient.exe')));
    assert.equal(spawns, 5, 'aliases must still perform the isolated Test selfcheck');
    marker = 'Product';
    for (const name of ['SplitViewerServer', 'LumaPlayerServer', 'PdfReaderServer']) fixture.verify(path.join(root, name + '.exe'));
    assert.equal(spawns, 8);
    marker = 'Test';
    assert.throws(() => fixture.verify(path.join(root, 'other/LumaPlayerServer.exe')));
    assert.throws(() => fixture.verify(path.join(root, 'UnknownProductServer.exe')));
    assert.equal(spawns, 9, 'Product paths still require their own isolated marker');
    marker = 'Guard';
    for (const name of ['NetClientManagerGuard1.1.exe', 'NetClientManagerGuard1.1', 'Guard'])
        fixture.verify(path.join(root, name));
    assert.equal(spawns, 12, 'Guard aliases must each perform the actual isolated Guard selfcheck');
    marker = 'Client';
    assert.throws(() => fixture.verify(path.join(root, 'other/NetClientManagerGuard1.1.exe')));
    assert.throws(() => fixture.verify(path.join(root, 'NetClientManagerGuardInjected.exe')));
    assert.equal(spawns, 13);

}

// Exercise the real fixture scope boundary without touching a production control directory.
function fixtureControlCase() {
    const proc = { env: {}, platform: 'win32', once() {} };
    let directory = false, stats = 0;
    const fixture = load('NetGatewayFixture.js', {
        'node:crypto': crypto, 'node:path': path,
        'node:fs': { statSync: () => { ++stats; return { isDirectory: () => directory }; } },
        'node:child_process': { spawnSync() { throw Error('Scope setup must not start a process'); } }
    }, { process: proc });
    const output = path.join(root, 'virtual-control-output');
    assert.throws(() => fixture.scope(output));
    assert.equal(proc.env.NET_GATEWAY_TEST_CONTROL_ROOT, undefined);
    assert.equal(proc.env.NET_GATEWAY_TEST_SCOPE, undefined);
    directory = true;
    const scope = fixture.scope(output);
    assert.match(scope, /^[0-9a-f]{32}$/);
    assert.equal(proc.env.NET_GATEWAY_TEST_CONTROL_ROOT, path.join(output, 'control'));
    const before = stats;
    assert.equal(fixture.scope(path.join(root, 'ignored-other-output')), scope);
    assert.equal(stats, before, 'an inherited control root is retained without creating another root');
    assert.equal(proc.env.NET_GATEWAY_TEST_CONTROL_ROOT, path.join(output, 'control'));
    proc.env.NET_GATEWAY_TEST_SCOPE = 'invalid';
    assert.throws(() => fixture.scope());
}

async function wxCase(mode) {
    let now = 0, live = 0, tlsStarts = 0, disconnects = 0, report, cliStarts = 0;
    const home = path.join(root, 'virtual-owned-wx-' + mode);
    const proc = new EventEmitter();
    Object.assign(proc, { argv: ['node', 'script', '--module=' + path.join(home, 'module.js'),
        '--output=' + path.join(home, 'output'), '--cli=' + path.join(home, 'cli.js'),
        '--helper=' + path.join(home, 'helper.js')], platform: 'win32', pid: 12345, execPath: 'node.exe' });
    const memoryFs = { constants: { COPYFILE_EXCL: 1 }, statSync: () => ({ isDirectory: () => true, isFile: () => true }),
        readdirSync: () => [], mkdirSync() {}, copyFileSync() {}, readFileSync: () => 'test certificate',
        openSync: () => 17, closeSync() {}, existsSync: p => p !== path.join(home, 'output'),
        writeFileSync(p, text) {
            if (mode === 'config-write' && p.endsWith('test-config.js')) throw Error('controlled config write failure');
            if (p.endsWith('report.json')) report = JSON.parse(text);
        } };
    const server = connected => {
        const value = new EventEmitter(); let active = false;
        value.listen = (_port, _address, done) => {
            if (connected) { active = true; ++live; ++tlsStarts;
                const peer = new EventEmitter(); peer.destroy = () => peer.emit('close'); connected(peer); }
            done();
        };
        value.address = () => ({ port: 52030 });
        value.close = done => { if (active) { --live; active = false; } done(); };
        return value;
    };
    const mini = { on() {}, disconnect() { ++disconnects; }, send: async () => ({}), async evaluate() {
        if (mode === 'late-result') now = 30001;
        if (mode === 'cancel-result') proc.emit('SIGINT');
        await Promise.resolve(); return { state: 'PASS' };
    } };
    const dependencies = {
        'node:fs': memoryFs, 'node:path': path, 'node:perf_hooks': { performance: { now: () => now } },
        'node:net': { createServer: () => server() }, 'node:tls': { createServer: (_options, connected) => server(connected) },
        'node:child_process': { spawn(_exe, args) {
            ++cliStarts;
            if (mode === 'cancel-cleanup' && args.includes('close')) proc.emit('SIGINT');
            if (mode === 'unresponsive-close' && args.includes('close')) {
                const child = new EventEmitter();
                child.kill = signal => {
                    if (signal === 'SIGKILL') queueMicrotask(() => child.emit('exit', null, signal));
                    return true;
                };
                child.unref = () => {};
                return child;
            }
            const child = new EventEmitter(); child.kill = () => { queueMicrotask(() => child.emit('exit', 1)); return true; };
            queueMicrotask(() => child.emit('exit', 0)); return child;
        } },
        './application_echo': { attachApplicationEcho(_socket, callbacks) {
            callbacks.onHello({ platform: 3 }); callbacks.onRpc(); callbacks.onApplicationBytes(65584);
        } }, './read_wasm': { readWasm: () => new Uint8Array() },
        [path.join(home, 'module.js')]: { sdk: { bits: 32, wasm: 'test.wasm' } },
        [path.join(home, 'helper.js')]: mode === 'missing-helper' ? Error('controlled missing helper') : { async connectBounded() {
            if (mode === 'late-connect') now = 30001;
            if (mode === 'cancel-connect') proc.emit('SIGINT');
            return mini;
        } }
    };
    const api = load('wx_smoke_test.js', dependencies, { process: proc,
        setTimeout: (fn, ms, ...args) => setTimeout(fn, mode === 'unresponsive-close' && ms >= 1000 ? (ms === 3000 ? 50 : 5) : ms, ...args),
        Date: class extends Date { static now() { return now; } } }, 'module.exports.controlledMain = main;');
    let escaped;
    try { await api.controlledMain(); } catch (error) { escaped = error; }
    assert.equal(tlsStarts, 1);
    assert.equal(live, 0, 'post-listen initialization and asynchronous failures must close the owned listener');
    if (mode === 'success') {
        assert.ifError(escaped); assert.equal(report.state, 'PASS'); assert.equal(proc.exitCode, 0);
    } else {
        assert.ok(escaped || report && report.state === 'FAIL', 'deadline/cancellation/setup failure cannot become PASS');
        assert.notEqual(proc.exitCode, 0);
    }
    if (mode === 'missing-helper' || mode === 'config-write') assert.equal(cliStarts, 0);
    else assert.equal(disconnects, 1);
}

async function tlsSetupCase() {
    let live = 0;
    const report = path.join(root, 'virtual-report-parent/result.json');
    const modulePath = path.join(root, 'virtual-module.js');
    const memoryFs = { readFileSync: () => 'test cert', mkdirSync() { throw Object.assign(Error('controlled ENOTDIR'), { code: 'ENOTDIR' }); } };
    const api = load('tls_interop_test.js', {
        'node:assert/strict': assert, 'node:crypto': crypto, 'node:fs': memoryFs, 'node:net': {}, 'node:path': path,
        'node:perf_hooks': { performance: { now: () => 0 } },
        'node:tls': { createServer() { const server = new EventEmitter();
            server.listen = (_port, _address, done) => { ++live; done(); };
            server.address = () => ({ port: 52030 }); server.close = done => { --live; done(); }; return server; } },
        './NetInterfaceRuntime': { NetInterfaceRuntime: { load: async () => ({}) } },
        './NetWxClient': {}, './NetInterfaceMessage': {}, './application_echo': {},
        './read_wasm': { readWasm: () => new Uint8Array() }, [modulePath]: {}
    }, { process: { argv: ['node', 'script', '--module=' + modulePath, '--report=' + report, '--instant'], versions: {} } },
    'module.exports.controlledMain = main;');
    await assert.rejects(api.controlledMain(), error => error.code === 'ENOTDIR');
    assert.equal(live, 0, 'invalid report parent cannot retain a live TLS listener');
}

async function builderCase(elapsed, mode = 'normal') {
    let now = 0, sent = 0, encodedTimeout, retired = 0;
    const { NetWxClient } = load('NetWxClient.js', {
        './NetInterfaceRuntime': {}, './NetInterfaceHandshake': {}, './NetInterfaceRequests': {},
        './NetWxGatewaySocket': {}, './NetWxServiceClient': {}
    });
    const client = new NetWxClient({ clock: () => now });
    client.ready = true;
    const record = new Uint32Array(16); record[4] = 7; record[5] = 3;
    client.requests = { begin: () => record, encode(timeout, payload) { encodedTimeout = timeout; return payload; },
        cancel() { ++retired; return record; } };
    client.sendFrame = () => { ++sent; };
    const pending = client.requestWithBuilder(1, 7, () => {
        now = elapsed;
        if (mode === 'disposed') { client.disposed = true; client.requests = null; client.finishRequest(record, client.rpcError(-10)); }
        return new Uint8Array([1, 0, 255]);
    }, 10);
    assert.deepEqual(Array.from(pending.requestId), [7, 3]);
    if (elapsed >= 10 || mode === 'disposed') {
        // Attach observation before asserting admission, including the deliberately broken baseline.
        pending.catch(() => {});
        assert.equal(sent, 0, 'expired/disposed builders must not reach business send');
        await assert.rejects(pending, error => error.code === (mode === 'disposed' ? -10 : -9));
        assert.equal(client.callbacks.size, 0);
        if (mode !== 'disposed') assert.equal(retired, 1);
    } else {
        assert.equal(sent, 1); assert.equal(encodedTimeout, 10 - elapsed, 'remote timeout uses only original remaining budget');
        client.finishRequest(record, null, new Uint8Array([9])); assert.deepEqual(Array.from(await pending), [9]);
    }
}

async function capacityCase(mode) {
    let held = false, admitted = 0, report;
    const output = path.join(root, 'virtual-capacity-' + mode), modulePath = path.join(output, 'module.js');
    const requests = [];
    const memoryFs = { existsSync: () => false, mkdirSync() {}, unlinkSync() { held = false; }, writeFileSync(file, text) {
        if (file.endsWith('.hold')) held = true;
        if (file.endsWith('result.json')) report = JSON.parse(text);
    } };
    class Deadline extends require('./NetTestDeadline') { constructor() { super(2000, 'integrity'); super.close(); } check() {} wait(value) { return Promise.resolve(value); } close() {} }
    const api = load('channel_capacity_process_test.js', {
        './NetTestDeadline': Deadline, 'node:fs': memoryFs, 'node:path': path, 'node:crypto': crypto,
        'node:assert/strict': assert, 'node:perf_hooks': { performance: { now: () => 0 } },
        './local_link_gateway_process_test': { start: () => ({ ready: Promise.resolve(['READY', '52030', '12345']),
            completed: Promise.resolve({ code: 0 }), cancel() {}, child: { exitCode: 0, signalCode: null } }) },
        './service_gateway_process_test': { TcpSocketHost: class {} },
        './NetInterfaceRuntime': { NetInterfaceRuntime: { load: async () => ({}) } },
        './read_wasm': { readWasm: () => new Uint8Array() }, [modulePath]: {},
        './NetWxClient': { createServiceClient() { return { ready: true, negotiated: { maxRequests: 8 }, async connect() {}, dispose() {}, request(_product, _type, body) {
            if (!held) return Promise.resolve(body);
            ++admitted;
            if (admitted === 9 && mode !== 'ninth-timeout') throw Object.assign(Error('admission rejected'), { code: mode === 'wrong-rejection' ? -9 : -3 });
            let reject;
            const pending = new Promise((_resolve, fail) => { reject = fail; });
            pending.requestId = [admitted, 0];
            pending.cancel = () => reject(Object.assign(Error('terminal'), { code: mode === 'cancel-timeout' ? -9 : -10 }));
            if (mode === 'ninth-timeout') queueMicrotask(() => reject(Object.assign(Error('accepted then timeout'), { code: -9 })));
            requests.push(pending); return pending;
        } }; } }
    }, { process: { argv: ['node', 'script', '--server=' + output + '/server.exe', '--module=' + modulePath, '--output=' + output] } },
    'module.exports.controlledMain = main;');
    let failed;
    try { await api.controlledMain(); } catch (error) { failed = error; }
    // Settle any rejected-path requests before checking results; never start real work in cleanup.
    requests.forEach(item => { item.catch(() => {}); item.cancel(); });
    await Promise.allSettled(requests);
    if (mode === 'success') { assert.ifError(failed); assert.equal(report.pass, true); }
    else assert.ok(failed && !(report && report.pass), 'capacity/cancellation mutant must fail: ' + mode);
}

function callbackCase(event) {
    const text = source('run_wasm_test.js');
    const start = text.indexOf('    let callbackError = null;', text.indexOf('async function senderDelivery('));
    const begin = start >= 0 ? start : text.indexOf('    let checks = 0;', text.indexOf('async function senderDelivery('));
    const helpers = text.slice(begin, text.indexOf('    try {\n        const node = start(', begin));
    const observerStart = text.indexOf('            const observed = ', begin);
    const listener = text.slice(observerStart, text.indexOf('            owners.push(sender);', observerStart));
    let callbacks;
    const runtime = { lastBindingError: null, createSender(value) { callbacks = value; return { sendRequest: () => Promise.resolve(-7) }; } };
    const api = vm.runInNewContext('(function(){' + helpers + listener + '\nreturn { observed, verify: () => {' +
        (start >= 0 ? 'checkCallbacks();' : '') + '}};})()', {
        runtime, assert, owners: [], note() {}, delay: async () => {}, trace: [], Uint8Array
    });
    const dispatch = (method, args) => { try { callbacks[method](...args); } catch (error) { runtime.lastBindingError = error; } };
    dispatch('onSessionReady', [1n]);
    if (event === 'duplicate') {
        dispatch('onSessionResult', [1n, 19n, 1, 0x7345, 4, new Uint8Array()]);
        dispatch('onSessionResult', [1n, 19n, 1, 0x7345, 4, new Uint8Array()]);
    } else if (event === 'frame') dispatch('onSessionFrame', []);
    else dispatch('onSessionClosed', [1n, -7, 0]);
    assert.throws(api.verify, 'binding-isolated listener failure must remain visible to the test');
}


// The actual CLI entrypoint must fail if module creation never resolves and Node drains its event loop.
function pendingEntryCase() {
    const { spawnSync } = require('node:child_process');
    const entry = path.join(root, 'wasm_file_flow_host_test.js');
    const script = [
        "const fs = require('node:fs'), vm = require('node:vm'), path = require('node:path');",
        "const entry = " + JSON.stringify(entry) + ";",
        "const modulePath = path.resolve('controlled-pending-module.js');",
        "process.argv = ['node', entry, '--module=' + modulePath, '--report=' + path.resolve('unused-report.json')];",
        "const controlledRequire = name => {",
        " if (name === 'node:fs/promises') return { mkdir: async () => {} };",
        " if (name === 'node:fs') return { writeFileSync() { throw Error('Unexpected report'); } };",
        " if (name === './WasmMemory') return { setModuleBits: value => value };",
        " if (name === './read_wasm') return { readWasm: () => Buffer.alloc(0) };",
        " if (name === modulePath) return () => new Promise(() => {});",
        " return require(name);",
        "};",
        "vm.runInNewContext(fs.readFileSync(entry, 'utf8'), { require: controlledRequire, process, Buffer, Uint8Array, console });"
    ].join('\n');
    const result = spawnSync(process.execPath, ['-e', script], { encoding: 'utf8', windowsHide: true, timeout: 1500 });
    assert.ifError(result.error);
    assert.equal(result.signal, null);
    assert.equal(result.status, 125, result.stderr || 'Unsettled main must not exit successfully');
    assert.equal(result.stdout, '');
}

// Exercise the exact public-binding contract listeners through a dispatcher that swallows callback exceptions.
function peerCallbackCase(event) {
    const text = source('run_wasm_test.js');
    const begin = text.indexOf('    let callbackError = null;', text.indexOf('async function peerContract('));
    const end = text.indexOf('    const entry = module.NetSender.instance();', begin);
    assert.ok(begin > 0 && end > begin);
    const api = vm.runInNewContext('(function(){' + text.slice(begin, end) +
        '\nreturn { listener, verify() { if (callbackError) throw callbackError; } };})()', {
        check(value) { assert.ok(value); },
        sender: { releaseGateway() {}, gatewayGeneration: () => 1n, lastGatewayError: () => -7 }
    });
    try {
        if (event === 'ready') api.listener.onSessionReady();
        else if (event === 'result') api.listener.onSessionResult();
        else if (event === 'frame') api.listener.onSessionFrame();
        else api.listener.onSessionClosed(0n);
    } catch (_) { /* The production callback boundary isolates listener exceptions. */ }
    assert.throws(api.verify, 'Forbidden peer callback must invalidate the test result');
}


async function senderCleanupCase(mode) {
    const text = source('run_wasm_test.js');
    const begin = text.indexOf('async function finishSenderDelivery(');
    const end = text.indexOf('\nasync function senderDelivery(', begin);
    const actions = [], stopFiles = [], children = [];
    const owners = [0, 1].map(index => ({
        closeGateway() { actions.push('close-' + index); if (mode === 'release') throw Error('close fault'); },
        pollGateway: () => 0,
        releaseGateway() { actions.push('release-' + index); if (mode === 'release') throw Error('release fault'); }
    }));
    for (let index = 0; index < 2; ++index) {
        let settle;
        const entry = { child: { exitCode: null, signalCode: null, kill() {
            actions.push('kill-' + index);
            if (mode !== 'unconfirmed') { this.exitCode = 1; settle({ code: 1, signal: null }); }
            return mode !== 'unconfirmed';
        } } };
        entry.cancel = () => entry.child.kill();
        entry.completed = new Promise((resolve, reject) => {
            settle = resolve;
            if (mode === 'report') { entry.child.exitCode = 0; reject(Error('report write fault')); }
            else if (mode === 'release') { entry.child.exitCode = 0; resolve({ code: 0, signal: null }); }
        });
        entry.completed.catch(() => {});
        children.push(entry);
    }
    const api = vm.runInNewContext('(function(){' + text.slice(begin, end) + '\nreturn finishSenderDelivery;})()', {
        require, path, fs: { writeFileSync(file) { stopFiles.push(file); if (mode === 'stop') throw Error('stop file fault'); } },
        setTimeout: callback => setImmediate(callback), clearTimeout: clearImmediate
    });
    const failure = await api(owners, children, path.resolve('controlled'), async () => {});
    assert.ok(failure, 'Cleanup failure must remain visible: ' + mode);
    assert.deepEqual(actions.filter(value => !value.startsWith('kill')), ['close-0', 'release-0', 'close-1', 'release-1']);
    assert.equal(stopFiles.length, 2, 'Both stop attempts survive earlier cleanup failure');
    if (mode === 'stop' || mode === 'unconfirmed') assert.equal(actions.filter(value => value.startsWith('kill')).length, 2);
    if (mode === 'unconfirmed') assert.ok(failure.errors.some(error => /exit was not confirmed/.test(error.message)));
    else assert.ok(children.every(entry => entry.child.exitCode !== null));
}


function fixtureScopeCase(mode) {
    const processHost = new EventEmitter();
    processHost.platform = 'linux';
    processHost.env = mode === 'inherited' ? { NET_GATEWAY_TEST_SCOPE: 'a'.repeat(32) } : {};
    let cleanups = 0;
    const fixture = load('NetGatewayFixture.js', {
        'node:crypto': crypto, 'node:path': path,
        'node:fs': { statSync: () => ({ size: 1, mtimeMs: 1 }) },
        'node:child_process': { spawnSync(file, args, options) {
            if (args[0] === '--cleanup-fixture-scope') {
                ++cleanups;
                assert.match(options.env.NET_GATEWAY_TEST_SCOPE, /^[0-9a-f]{32}$/);
                return { status: mode === 'busy' ? 1 : 0, stdout: '' };
            }
            assert.equal(args[0], '--fixture-selfcheck');
            return { status: 0, stdout: 'NET_GATEWAY_ISOLATED_FIXTURE ' +
                (path.basename(file).startsWith('NetServerManager') ? 'Server' : 'Test') };
        } }
    }, { process: processHost });
    fixture.scope();
    if (mode !== 'missing') fixture.verify(path.join(root, 'NetServerManager1.1'));
    processHost.emit('beforeExit');
    assert.equal(cleanups, mode === 'inherited' || mode === 'missing' ? 0 : 1);
    assert.equal(processHost.exitCode || 0, mode === 'busy' || mode === 'missing' ? 1 : 0);
    processHost.emit('beforeExit');
    assert.equal(cleanups, mode === 'inherited' || mode === 'missing' ? 0 : 1);
}

// Empty performance selections must fail before starting a host or creating a success report.
async function emptyOneWayCase() {
    let starts = 0, writes = 0;
    const home = path.join(root, 'virtual-empty-oneway');
    const api = load('gateway_oneway_performance_test.js', {
        fs: { existsSync: () => false, mkdirSync() { ++writes; }, writeFileSync() { ++writes; } },
        path, assert: { strict: assert },
        './local_link_gateway_process_test': { start() { ++starts; throw Error('Unexpected child start'); } },
        './NetPerformanceAssertions': { summarize: () => [] }, './NetTestDeadline': class {}
    }, { process: { platform: 'win32', argv: ['node', 'script',
        '--server=' + path.join(home, 'server.exe'), '--client=' + path.join(home, 'client.exe'),
        '--output=' + path.join(home, 'result'), '--producers=1', '--sessions=4'] } },
    'module.exports.controlledMain = main;');
    await assert.rejects(api.controlledMain(), /No executable producer\/session combination/);
    assert.equal(starts, 0);
    assert.equal(writes, 0, 'Invalid selection cannot create an empty success report');
}

// Independent fixtures describe the four identity scenarios selected by batch,
// not the validator's internal registry. Mutants keep process success and (where
// applicable) dishonest summary counters, to isolate report validation itself.
function reportFixtures() {
    const good = { total: 4, pass: 4, results: [
        { case: 'bootstrap', pass: true }, { case: 'restart', pass: true },
        { case: 'delete-and-rebuild', pass: true }, { case: 'reject-corruption-without-overwrite', pass: true }
    ] };
    const encode = change => { const report = JSON.parse(JSON.stringify(good)); change(report); return JSON.stringify(report); };
    return [
        ['missing', null], ['empty', ''], ['empty-object', '{}'], ['empty-rows', encode(report => { report.results = []; })],
        ['all-skipped', encode(report => report.results.forEach(row => { row.pass = false; row.state = 'NOT_RUN'; }))],
        ['omitted', encode(report => { report.results.pop(); })],
        ['duplicate', encode(report => { report.results[3] = report.results[0]; })],
        ['failed-exit-zero', encode(report => { report.results[1].pass = false; report.results[1].state = 'FAIL'; })],
        ['incorrect-summary', encode(report => { report.pass = 3; })],
        ['truncated', JSON.stringify(good).slice(0, -1)],
        ['duplicate-json-key', JSON.stringify(good).replace('"pass":4', '"pass":0,"pass":4')],
        ['correct', JSON.stringify(good)]
    ];
}

// Synthetic report inputs validate the gate only; they never claim official tool execution.
function wxReportFixtures() {
    const good = { state: 'PASS', tlsConnections: 1, receivedBytes: 65584, requests: 1,
        app: { state: 'PASS', cases: [{ id: 400, state: 'PASS' }, { id: 401, state: 'PASS', bytes: 65536 }] } };
    const encode = change => { const value = JSON.parse(JSON.stringify(good)); change(value); return JSON.stringify(value); };
    return [
        ['missing', null], ['correct', JSON.stringify(good)],
        ['bootstrap-only', encode(value => { value.state = 'BOOTSTRAP_READY'; })],
        ['wrong-bytes', encode(value => { --value.receivedBytes; })],
        ['missing-request', encode(value => { delete value.requests; })],
        ['extra-tls', encode(value => { ++value.tlsConnections; })],
        ['missing-app-case', encode(value => { value.app.cases.pop(); })],
        ['duplicate-app-case', encode(value => { value.app.cases[1].id = 400; })],
        ['failed-app-case', encode(value => { value.app.cases[1].state = 'FAIL'; })],
        ['wrong-app-bytes', encode(value => { --value.app.cases[1].bytes; })],
        ['close-failed', encode(value => { value.closeError = 'Controlled close failure'; })],
        ['disconnect-failed', encode(value => { value.disconnectError = 'Controlled disconnect failure'; })],
        ['tls-failed', encode(value => { value.peerTlsError = 'Controlled TLS failure'; })],
        ['uncaught-exception', encode(value => { value.exceptions = ['Controlled exception']; })],
        ['invalid-exceptions', encode(value => { value.exceptions = {}; })]
    ];
}

// Only the gateway-owned report interface is checked; no Account/MySQL/Qt process runs here.
function accountReportFixtures() {
    return [
        { suite: 'account-bridge', file: 'account-bridge.json', script: 'run_wasm_test.js',
            good: { status: 'PASS', bits: 32, checks: 49, account: { bits: 32 }, peer: { bits: 32 } },
            mutations: [
                value => { --value.checks; }, value => { value.bits = 16; },
                value => { value.account.bits = 64; }, value => { delete value.peer; },
                value => { value.fileOnlyHost = { accountLoads: 1, peerLoads: 1, dynamicAttempts: 0 }; },
                value => { value.status = 'FAIL'; }
            ] },
        { suite: 'luma-account', file: 'luma-account/result.json', script: 'luma_account_process_test.js',
            good: { pass: true, product: 101, ordinaryVipLevel: 0, realServices: true,
                passwordOperationsRejectForgery: true, registration: true, logoutAndLogin: true, gui: false },
            mutations: [
                value => { ++value.product; }, value => { ++value.ordinaryVipLevel; },
                value => { value.realServices = false; }, value => { delete value.passwordOperationsRejectForgery; },
                value => { value.registration = false; }, value => { value.logoutAndLogin = false; },
                value => { delete value.gui; }, value => { value.pass = false; }
            ] }
    ];
}

function reportContractCases() {
    const reports = require('./NetTestSuiteReport');
    for (const [mode, text] of reportFixtures()) {
        const check = () => reports.validateFile('identity', root, file => {
            assert.equal(file, path.join(root, 'identity/result.json'));
            if (text === null) throw Object.assign(Error('Controlled missing report'), { code: 'ENOENT' });
            return text;
        });
        if (mode === 'correct') assert.equal(check(), true);
        else assert.throws(check, undefined, 'Report mutant accepted: ' + mode);
    }
    for (const [mode, text] of wxReportFixtures()) {
        const check = () => reports.validateFile('wx', root, file => {
            assert.equal(file, path.join(root, 'wx/report.json'));
            if (text === null) throw Object.assign(Error('Controlled missing report'), { code: 'ENOENT' });
            return text;
        });
        if (mode === 'correct') assert.equal(check(), true);
        else assert.throws(check, undefined, 'WeChat report mutant accepted: ' + mode);
    }
    for (const fixture of accountReportFixtures()) {
        assert.equal(reports.validateFile(fixture.suite, root, file => {
            assert.equal(file, path.join(root, fixture.file)); return JSON.stringify(fixture.good);
        }), true);
        for (const change of fixture.mutations) {
            const value = JSON.parse(JSON.stringify(fixture.good)); change(value);
            assert.throws(() => reports.validateValue(fixture.suite, value), undefined, fixture.suite);
        }
        assert.throws(() => reports.validateValue(fixture.suite, { ...fixture.good, cleanupError: 'Controlled cleanup failure' }));
        assert.throws(() => reports.validateFile(fixture.suite, root, () => { throw Error('Missing report'); }));
    }
    assert.throws(() => reports.validateText('unregistered-suite', '{"pass":true}'));
    const terminal = { suite: 'deadline-assertions', complete: true,
        rows: [{ id: 1, state: 'PASS' }, { id: 2, state: 'PASS' }, { id: 3, state: 'PASS' }, { id: 4, state: 'PASS' }] };
    const line = 'NET_TEST_REPORT ' + JSON.stringify(terminal) + '\n';
    assert.equal(reports.validateText('deadline-assertions', 'diagnostic only\n' + line), true);
    for (const text of ['PASS\n', line + line, line + 'after terminal\n', line.replace('"complete":true', '"complete":false'),
        line.replace('"id":4', '"id":3'), line.replace('"id":4,"state":"PASS"', '"id":4,"state":"NOT_RUN"')]) {
        assert.throws(() => reports.validateText('deadline-assertions', text));
    }
    // Single integrated scenarios still require their declared completion
    // witnesses; an otherwise truthful pass:true cannot hide a missing phase.
    const capacity = { pass: true, online: 40, negotiatedRequestLimit: 8, limitSource: 'service-fixture',
        ninthRequestRejected: true, remainingClientHealthy: true };
    assert.equal(reports.validateValue('channel_capacity', capacity), true);
    const incomplete = { ...capacity }; delete incomplete.ninthRequestRejected;
    assert.throws(() => reports.validateValue('channel_capacity', incomplete));
    assert.throws(() => reports.validateValue('channel_capacity', { ...capacity, remainingClientHealthy: false }));
    const faults = ['service-only', 'gateway-and-service', 'silent-node-loss'];
    const recovered = faults.map(fault => ({ fault, status: 'PASS', migrants: 8, retainedHealthy: 4,
        capacityEach: 8, initialSurvivorOccupancy: [3, 1], migratedToSurvivors: [3, 5],
        automaticRecoveryMs: 15, sameCallerObjects: true, learnedNodesFromSingleSeed: true,
        heartbeatFallbackWithoutTcpNotification: fault === 'silent-node-loss', newTlsGenerations: true,
        interruptedTerminals: Array(8).fill(1), noBusinessReplay: true, initialRetryBeforeHealthyBaseline: 0,
        healthyGenerationsPreserved: true }));
    const balanced = { status: 'PASS', results: recovered };
    assert.equal(reports.validateValue('balanced-failover', balanced), true);
    for (const change of [{ noBusinessReplay: false }, { migratedToSurvivors: [8, 0] },
        { migratedToSurvivors: [6, 2] }, { migratedToSurvivors: [5, 3] }, { interruptedTerminals: [2, 1, 1, 1, 1, 1, 1, 0] },
        { healthyGenerationsPreserved: false }, { newTlsGenerations: undefined }]) {
        const results = recovered.map((item, index) => index === 1 ? { ...item, ...change } : item);
        assert.throws(() => reports.validateValue('balanced-failover', { ...balanced, results }));
    }
}

function batchReportCases(executable, output) {
    const { spawnSync } = require('node:child_process');
    assert.ok(path.isAbsolute(executable) && path.isAbsolute(output));
    assert.equal(fs.existsSync(output), false, 'Use a fresh owned evidence directory');
    const repository = path.join(output, 'repository');
    const directory = path.join(repository, 'src/NetGatewayTest/NetGatewayTest');
    fs.mkdirSync(directory, { recursive: true });
    fs.copyFileSync(path.join(__dirname, 'NetTestSuiteReport.js'), path.join(directory, 'NetTestSuiteReport.js'), fs.constants.COPYFILE_EXCL);
    const observations = [];
    for (const [mode, text] of reportFixtures()) {
        // This test-only replacement has no business host. It exits 0 even for
        // missing/invalid evidence. The actual C++ batch must reject the result.
        const stub = [
            "const fs=require('node:fs'), path=require('node:path');",
            "const output=process.argv.find(value=>value.startsWith('--output=')).slice(9);",
            'const text=' + JSON.stringify(text) + ';',
            "if(text!==null){fs.mkdirSync(output);fs.writeFileSync(path.join(output,'result.json'),text);}",
            "process.stdout.write('CONTROLLED_REPORT_PRODUCER_EXIT_ZERO\\n');process.exitCode=0;"
        ].join('\n');
        fs.writeFileSync(path.join(directory, 'gateway_identity_process_test.js'), stub);
        const destination = path.join(output, mode);
        const result = spawnSync(executable, ['--batch', '--bin=' + path.join(output, 'absent-bin'),
            '--module=' + path.join(output, 'absent.js'), '--node=' + process.execPath,
            '--repository=' + repository, '--output=' + destination, '--only=identity'],
        { encoding: 'utf8', windowsHide: true, timeout: 10000, maxBuffer: 1024 * 1024 });
        fs.writeFileSync(path.join(output, mode + '.log'), (result.stdout || '') + (result.stderr || ''), { flag: 'wx' });
        assert.ifError(result.error); assert.equal(result.signal, null);
        const report = JSON.parse(fs.readFileSync(path.join(destination, 'result.json'), 'utf8'));
        assert.equal(report.complete, true); assert.equal(report.results.length, 1);
        const row = report.results[0];
        assert.equal(row.suite, 'identity'); assert.equal(row.exitCode, 0, 'Mutation must reach the report gate after child exit 0');
        assert.equal(row.state, mode === 'correct' ? 'PASS' : 'FAIL', mode);
        assert.equal(row.pass, mode === 'correct'); assert.equal(report.pass, mode === 'correct');
        assert.equal(result.status, mode === 'correct' ? 0 : 1, mode);
        observations.push({ mode, producerExit: row.exitCode, batchExit: result.status, state: row.state });
    }
    const wxModes = new Set(['missing', 'correct', 'bootstrap-only', 'wrong-bytes', 'duplicate-app-case', 'close-failed', 'uncaught-exception']);
    for (const [mode, text] of wxReportFixtures().filter(([name]) => wxModes.has(name))) {
        const stub = [
            "const fs=require('node:fs'), path=require('node:path');",
            "const output=process.argv.find(value=>value.startsWith('--output=')).slice(9);",
            'const text=' + JSON.stringify(text) + ';',
            "if(text!==null){fs.mkdirSync(output);fs.writeFileSync(path.join(output,'report.json'),text);}",
            "process.stdout.write('CONTROLLED_WX_REPORT_ONLY_EXIT_ZERO\\n');process.exitCode=0;"
        ].join('\n');
        fs.writeFileSync(path.join(directory, 'wx_smoke_test.js'), stub);
        const destination = path.join(output, 'wx-' + mode);
        const result = spawnSync(executable, ['--batch', '--bin=' + path.join(output, 'absent-bin'),
            '--module=' + path.join(output, 'absent.js'), '--node=' + process.execPath,
            '--repository=' + repository, '--output=' + destination, '--only=wx', '--wx-cli=' + process.execPath],
        { encoding: 'utf8', windowsHide: true, timeout: 10000, maxBuffer: 1024 * 1024 });
        fs.writeFileSync(path.join(output, 'wx-' + mode + '.log'), (result.stdout || '') + (result.stderr || ''), { flag: 'wx' });
        assert.ifError(result.error); assert.equal(result.signal, null);
        const report = JSON.parse(fs.readFileSync(path.join(destination, 'result.json'), 'utf8'));
        assert.equal(report.complete, true); assert.equal(report.results.length, 1);
        const row = report.results[0];
        assert.equal(row.suite, 'wx'); assert.equal(row.exitCode, 0, 'Synthetic producer must reach the real report gate');
        assert.equal(row.state, mode === 'correct' ? 'PASS' : 'FAIL', mode);
        assert.equal(row.pass, mode === 'correct'); assert.equal(report.pass, mode === 'correct');
        assert.equal(result.status, mode === 'correct' ? 0 : 1, mode);
        observations.push({ suite: 'wx', mode, producerExit: row.exitCode, batchExit: result.status, state: row.state });
    }
    for (const fixture of accountReportFixtures()) {
        const wrong = JSON.parse(JSON.stringify(fixture.good)); fixture.mutations[0](wrong);
        const selections = [['missing', null], ['wrong', wrong], ['correct', fixture.good]];
        if (fixture.suite === 'luma-account') selections.push(['unexpected-gui', { ...fixture.good, gui: true }]);
        for (const [mode, value] of selections) {
            const reportTarget = fixture.suite === 'account-bridge' ?
                "process.argv.find(value=>value.startsWith('--report=')).slice(9)" :
                "path.join(process.argv.find(value=>value.startsWith('--output=')).slice(9),'result.json')";
            const stub = [
                "const fs=require('node:fs'), path=require('node:path');",
                'const target=' + reportTarget + ', value=' + JSON.stringify(value) + ';',
                "if(value!==null){fs.mkdirSync(path.dirname(target),{recursive:true});fs.writeFileSync(target,JSON.stringify(value));}",
                "process.stdout.write('CONTROLLED_ACCOUNT_REPORT_ONLY_EXIT_ZERO\\n');process.exitCode=0;"
            ].join('\n');
            fs.writeFileSync(path.join(directory, fixture.script), stub);
            const destination = path.join(output, fixture.suite + '-' + mode);
            const result = spawnSync(executable, ['--batch', '--bin=' + path.join(output, 'absent-bin'),
                '--module=' + path.join(output, 'absent.js'), '--protocol-module=' + path.join(output, 'absent-protocol.js'),
                '--account-module=' + path.join(output, 'absent-account.js'), '--mysql-config=' + path.join(output, 'absent.ini'),
                '--node=' + process.execPath, '--repository=' + repository, '--output=' + destination, '--only=' + fixture.suite],
            { encoding: 'utf8', windowsHide: true, timeout: 10000, maxBuffer: 1024 * 1024 });
            fs.writeFileSync(path.join(output, fixture.suite + '-' + mode + '.log'),
                (result.stdout || '') + (result.stderr || ''), { flag: 'wx' });
            assert.ifError(result.error); assert.equal(result.signal, null);
            const report = JSON.parse(fs.readFileSync(path.join(destination, 'result.json'), 'utf8'));
            assert.equal(report.complete, true); assert.equal(report.results.length, 1);
            const row = report.results[0];
            assert.equal(row.suite, fixture.suite); assert.equal(row.exitCode, 0);
            assert.equal(row.state, mode === 'correct' ? 'PASS' : 'FAIL', mode);
            assert.equal(row.pass, mode === 'correct'); assert.equal(report.pass, mode === 'correct');
            assert.equal(result.status, mode === 'correct' ? 0 : 1, mode);
            observations.push({ suite: fixture.suite, mode, producerExit: row.exitCode, batchExit: result.status, state: row.state });
        }
    }
    // A zero-exit checker that never validates the suite must not turn an empty result into PASS.
    fs.writeFileSync(path.join(directory, 'NetTestSuiteReport.js'), 'process.exitCode = 0;');
    const silent = path.join(output, 'silent-checker');
    const result = spawnSync(executable, ['--batch', '--bin=' + path.join(output, 'absent-bin'),
        '--module=' + path.join(output, 'absent.js'), '--node=' + process.execPath,
        '--repository=' + repository, '--output=' + silent, '--only=identity'],
    { encoding: 'utf8', windowsHide: true, timeout: 10000 });
    assert.ifError(result.error); assert.equal(result.signal, null); assert.equal(result.status, 1);
    const rejected = JSON.parse(fs.readFileSync(path.join(silent, 'result.json'), 'utf8'));
    assert.equal(rejected.results[0].exitCode, 0); assert.equal(rejected.results[0].state, 'FAIL');
    fs.writeFileSync(path.join(output, 'observations.json'), JSON.stringify(observations, null, 2), { flag: 'wx' });
}

async function main() {
    if (process.argv.includes('--report-selfcheck')) {
        const option = name => {
            const values = process.argv.filter(value => value.startsWith(name + '='));
            assert.equal(values.length, 1); return path.resolve(values[0].slice(name.length + 1));
        };
        reportContractCases();
        batchReportCases(option('--batch-executable'), option('--output'));
        console.log(JSON.stringify({ suite: 'REPORT_SELFCHECK', complete: true,
            rows: [{ id: 1, state: 'PASS' }, { id: 2, state: 'PASS' }] }));
        return;
    }
    await test('service READY identity and PID reuse', serviceIdentityCase);
    await test('exact fixture aliases retain selfcheck', fixtureCases);
    await test('fixture control root and inherited scope', fixtureControlCase);
    for (const mode of ['owned', 'inherited', 'busy', 'missing']) await test('POSIX scope owner ' + mode, () => fixtureScopeCase(mode));
    for (const mode of ['success', 'late-result', 'cancel-result', 'cancel-cleanup', 'unresponsive-close', 'missing-helper', 'config-write', 'late-connect', 'cancel-connect'])
        await test('wx smoke ' + mode, () => wxCase(mode));
    await test('TLS report setup ownership', tlsSetupCase);
    await test('empty one-way performance selection', emptyOneWayCase);
    for (const elapsed of [0, 4, 10, 100]) await test('builder original deadline elapsed=' + elapsed, () => builderCase(elapsed));
    await test('builder disposal before send', () => builderCase(4, 'disposed'));
    for (const mode of ['success', 'ninth-timeout', 'wrong-rejection', 'cancel-timeout'])
        await test('channel capacity ' + mode, () => capacityCase(mode));
    for (const event of ['duplicate', 'frame', 'close']) await test('sticky callback ' + event, () => callbackCase(event));
    for (const mode of ['release', 'stop', 'report', 'unconfirmed']) await test('sender cleanup ' + mode, () => senderCleanupCase(mode));
    await test('unsettled Node main exits as failure', pendingEntryCase);
    for (const event of ['ready', 'result', 'frame', 'closed']) await test('sticky peer callback ' + event, () => peerCallbackCase(event));
    await test('batch report contract rejection matrix', reportContractCases);
    const failed = rows.filter(row => row.state === 'FAIL').length;
    console.log(JSON.stringify({ suite: 'TEST_INTEGRITY', sourceRoot: root, tests: rows.length, failed,
        scope: 'Offline real JavaScript entrypoints and callbacks with controlled fake hosts; no native/network/device verification', rows }, null, 2));
    process.exitCode = failed ? 1 : 0;
}

process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 2; });