'use strict';

// Execute the real suite source with controlled process/network/module boundaries.
// These checks never start a gateway, AccountServer, MySQL client or TCP listener.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { EventEmitter } = require('node:events');
const Deadline = require('./NetTestDeadline');

const turn = () => new Promise(resolve => setImmediate(resolve));
async function until(predicate, message) {
    for (let count = 0; count < 100 && !predicate(); ++count) await turn();
    assert.ok(predicate(), message);
}

async function probe(root, leaf, phase, mode, caseId) {
    const filename = path.join(root, leaf);
    let source = fs.readFileSync(filename, 'utf8');
    source = source.replace(/^(?:process[.]exitCode = 125; )?(?:bounded\()?main\(\).*\.catch\(.*$/m, '');
    source += '\nmodule.exports.probeMain = main;';
    const children = [], clients = [], sockets = [], deadlines = [], reports = [], logs = [];
    const timers = new Map(), deferred = [];
    let reached = false, stopped = false, allowExit = mode === 'normal', settled = false, failure;
    let lateStarts = 0, lateClients = 0, lateWrites = 0, runtimeDisposed = 0, proxyClosed = 0;
    let now = 0;
    let stopWriteFailed = false;
    const point = (name, value) => {
        if (phase !== name) return Promise.resolve(value);
        reached = true;
        if (mode === 'failure') return Promise.reject(new Error('Original startup failure'));
        return new Promise(resolve => deferred.push(() => resolve(value)));
    };
    class ObservedDeadline extends Deadline {
        constructor(ms, label) { super(ms, label); this.probeLabel = label; deadlines.push(this); }
    }
    const finish = entry => {
        entry.stopRequested = true;
        if (!allowExit || entry.child.exitCode !== null) return;
        entry.child.exitCode = 0;
        entry.resolve({ code: 0, signal: null, stderr: '', stdout: 'GATEWAY_STOPPED ACCOUNT_STOPPED completed=2 bad=0 code=0 results=1 closes=1 bad=0 results=5 closes=1 bad=0' });
    };
    const start = (executable, args, name) => {
        if (stopped) ++lateStarts;
        const entry = { name, child: { pid: 12345 + children.length, exitCode: null, signalCode: null,
            stdout: new EventEmitter(), stderr: new EventEmitter(), kill() { finish(entry); return true; } } };
        entry.cancel = () => entry.child.kill();
        entry.completed = new Promise(resolve => { entry.resolve = resolve; });
        const stop = args.find(value => value.startsWith('--stop-file='));
        entry.stopFile = stop && stop.slice('--stop-file='.length);
        children.push(entry);
        if (phase === 'completed:' + name) reached = true;
        const ready = ['READY', name.includes('account') ? String(children.length) : '1234', String(entry.child.pid)];
        if (name === 'client') ready[1] = String(entry.child.pid);
        entry.ready = point('ready:' + name, ready);
        entry.record = prefix => {
            assert.equal(prefix, 'CLIENT_STACK_STATE');
            return Promise.resolve({ pid: entry.child.pid, birth: '1', guard: 123, guardBirth: '2',
                launch: '3', epoch: '4', owned: true });
        };
        if (mode === 'normal' && leaf !== 'gateway_process_test.js') finish(entry);
        if (mode === 'early-exit') { entry.child.exitCode = 7; entry.resolve({ code: 7, signal: null, stdout: '', stderr: '' }); }
        return entry;
    };
    const ini = '[MySQL]\nHost=127.0.0.1\nPort=3306\nUser=fixture\nPassword=fixture\nDatabase=fixture\n';
    const files = { existsSync: () => false, mkdirSync() {}, copyFileSync() {}, statSync: () => ({ size: 1 }),
        readFileSync: () => ini,
        writeFileSync(file, body) {
            if (mode === 'stop-file-error' && stopped && /(?:\.stop|-stop\.txt)$/.test(file) && !stopWriteFailed) {
                stopWriteFailed = true;
                throw new Error('Stop file write failure');
            }
            reports.push({ file, body: String(body) });
            const previous = allowExit;
            if (!stopped && mode !== 'failure') allowExit = true;
            for (const entry of children) if (file === entry.stopFile || file.endsWith(entry.name + '.stop')) finish(entry);
            allowExit = previous;
        } };
    const runtime = { module: { _netTestInterfaceMessageCreate() {} }, dispose() { ++runtimeDisposed; } };
    const createClient = (configuration, options) => {
        if (stopped) ++lateClients;
        const clientOptions = options || configuration;
        const client = { disposed: false, released: false, ready: true, requests: { count: () => 0 },
            negotiated: { maxRequests: 32, capabilities: 15 },
            connect() {
                if (stopped) ++lateWrites;
                if (clientOptions.serviceId === 0x76543210) return Promise.reject(Object.assign(new Error('Unavailable'), { code: -8 }));
                return point('connect', undefined);
            },
            request(product, type, bytes) { if (stopped) ++lateWrites; return point('request', bytes); },
            dispose() { this.disposed = true; this.released = mode !== 'release-timeout'; },
            sendFrame() { if (stopped) ++lateWrites; this.disposed = true; if (clientOptions.onClose) clientOptions.onClose(); }
        };
        clients.push(client);
        return client;
    };
    class Socket extends EventEmitter {
        constructor() { super(); if (stopped) ++lateClients; this.destroyed = false; sockets.push(this); }
        destroy() { this.destroyed = true; }
        write() { if (stopped) ++lateWrites; }
    }
    const net = {
        createServer(accept) {
            if (stopped) ++lateClients;
            const server = new EventEmitter();
            server.listen = (port, host, callback) => { point('proxy', null).then(callback); };
            server.address = () => ({ port: 13306 });
            server.close = callback => { ++proxyClosed; if (callback) callback(); };
            server.accept = accept;
            return server;
        },
        createConnection() {
            const socket = new Socket();
            point('plaintext', null).then(() => { socket.emit('connect'); socket.emit('close'); });
            return socket;
        },
        connect() { throw new Error('Unexpected MySQL upstream creation'); }
    };
    const tls = { connect(options) {
        const socket = options.socket;
        point('tls-secure', null).then(() => {
            socket.emit('secureConnect');
            return point('tls-close', null);
        }).then(() => socket.emit('close'));
        return socket;
    } };
    const scriptModule = { exports: {} };
    const requireProbe = name => {
        if (name === 'node:fs') return files;
        if (name === 'node:net') return net;
        if (name === 'node:tls') return tls;
        if (name === 'node:perf_hooks') return { performance: { now: () => now } };
        if (name === 'node:child_process') return { spawnSync() { throw new Error('Unexpected MySQL execution'); } };
        if (name === './NetTestDeadline') return ObservedDeadline;
        if (name === './NetGatewayFixture') return { scope() {}, verify() {}, publicAuthority: () => 'fixture' };
        if (name === './NetGatewayTlsSocket') return { NetGatewayTlsSocket: Socket };
        if (name === './local_link_gateway_process_test' || name === './NetTestProcessHost') return { start };
        if (name === './service_gateway_process_test') return { TcpSocketHost: Socket };
        if (name === './account_service_process_test') return { createMysqlTestConfig: (input, output) => output };
        if (name === './read_wasm') return { readWasm: () => Buffer.alloc(0) };
        if (name === './NetInterfaceRuntime') return { NetInterfaceRuntime: { load: () => point('module', runtime) }, NetPeerRuntime: { load: () => point('module', runtime) } };
        if (name.endsWith('NetWxClient')) return { createWxClient: createClient, createServiceClient: createClient };
        if (name.endsWith('AccountRuntime')) return { loadAccountRuntime: () => point('account-module', {}) };
        if (name.endsWith('NetAccountClient')) return { NetAccountClient: class { setConnection() {} dispose() {} } };
        if (name.endsWith('NetInterfaceMessage') || name.endsWith('AccountProtocol')) return {};
        if (path.isAbsolute(name)) return Object.assign(() => {}, { sdk: { bits: 32 } });
        return require(name);
    };
    requireProbe.main = {};
    const absolute = name => path.resolve(name);
    let args;
    if (leaf === 'gateway_process_test.js') args = ['--module=' + absolute('module'), '--executable=' + absolute('gateway'),
        '--report=' + absolute('report'), '--cases=' + (caseId || 301)];
    else if (leaf === 'desktop_gateway_process_test.js') args = ['--gateway=' + absolute('gateway'), '--client-manager=' + absolute('client'),
        '--probe=' + absolute('probe'), '--report=' + absolute('report'), '--instant'];
    else if (leaf === 'account_service_process_test.js') args = ['--gateway=' + absolute('gateway'), '--account=' + absolute('account'),
        '--mysql-config=' + absolute('mysql'), '--report=' + absolute('report'), '--instant'];
    else args = ['gateway', 'account', 'service', 'luma-service', 'pdf-service', 'module', 'account-module', 'mysql-config', 'mysql-client', 'output']
        .map(name => '--' + name + '=' + absolute(name === 'gateway' ? 'NetGatewayTestNode' + (process.platform === 'win32' ? '.exe' : '') :
            name === 'service' ? 'SplitViewerServer' + (process.platform === 'win32' ? '.exe' : '') : name));
    const host = new EventEmitter();
    Object.assign(host, { argv: ['node', filename].concat(args), env: {}, platform: process.platform });
    vm.runInNewContext(source, { require: requireProbe, module: scriptModule, process: host, Buffer, Uint8Array, DataView,
        __dirname: path.dirname(filename), console: { log(...items) { logs.push(items.join(' ')); }, error() {} },
        setTimeout(callback, ms) { const id = {}; timers.set(id, { callback, ms }); return id; },
        clearTimeout(id) { timers.delete(id); } }, { filename });
    const operation = scriptModule.exports.probeMain().then(() => { settled = true; }, error => { failure = error; settled = true; });
    try {
        if (mode === 'normal' || mode === 'early-exit') {
            await until(() => settled, leaf + ': normal flow did not finish');
            assert.equal(failure, undefined);
            assert.equal(host.exitCode, mode === 'early-exit' ? 1 : 0, leaf + ': unexpected completion result');
            if (mode === 'normal') assert.ok(reports.some(item => /"state"\s*:\s*"PASS"/.test(item.body)), leaf + ': normal result missing');
            else assert.ok(reports.some(item => item.body.includes('Owned child exited before its stop request')), 'Early exit was not retained');
        } else {
            await until(() => reached || settled, leaf + ': did not reach ' + phase);
            assert.equal(reached, true, leaf + ': pause point not reached: ' + (failure && failure.stack));
            if (mode === 'failure') await until(() => children.some(entry => entry.stopRequested), leaf + ': failure did not enter cleanup');
            stopped = true;
            if (mode === 'timeout') {
                const labels = ['Gateway process test', 'Desktop gateway process test', 'Account service process test', 'Recovery integration'];
                const lifecycle = deadlines.filter(value => labels.includes(value.probeLabel));
                assert.equal(lifecycle.length, 1, leaf + ': expected shared lifecycle deadline');
                lifecycle[0].expire();
            } else host.emit(['failure', 'release-timeout', 'stop-file-error'].includes(mode) ? 'SIGTERM' : mode);
            for (let count = 0; count < 10; ++count) await turn();
            if (children.length) {
                assert.equal(settled, false, leaf + ': cancelled cleanup skipped live children');
                allowExit = true;
                // Sequential graceful cleanup may request later children only after the first exits.
                for (let count = 0; count < 100 && !settled; ++count) {
                    for (const child of children) if (child.stopRequested) finish(child);
                    if (mode === 'release-timeout') for (const [id, timer] of timers) if (timer.ms === 10) {
                        timers.delete(id); now += 1000; timer.callback();
                    }
                    await turn();
                }
            }
            await until(() => settled, leaf + ': cancellation did not settle before old completion');
            assert.ok(failure || host.exitCode > 0, leaf + ': cancelled flow reported success');
            assert.ok(children.every(entry => entry.child.exitCode !== null), leaf + ': live owned child after cleanup');
            const starts = children.length;
            while (deferred.length) deferred.shift()();
            for (let count = 0; count < 20; ++count) await turn();
            assert.equal(lateStarts, 0, leaf + ': late process start');
            assert.equal(lateClients, 0, leaf + ': late endpoint creation');
            assert.equal(lateWrites, 0, leaf + ': late network write');
            assert.equal(children.length, starts, leaf + ': child collection changed after cleanup');
            assert.ok(clients.every(client => client.disposed), leaf + ': client not disposed');
            assert.ok(sockets.every(socket => socket.destroyed), leaf + ': socket not destroyed');
            assert.ok(reports.every(item => !/"state"\s*:\s*"PASS"|"pass"\s*:\s*true/.test(item.body)), leaf + ': late PASS report');
            assert.ok(logs.every(value => !/\bPASS\b/.test(value)), leaf + ': late PASS log');
            if (leaf === 'account_recovery_process_test.js') {
                assert.ok(proxyClosed > 0, 'Recovery proxy not closed');
                if (mode === 'release-timeout') {
                    assert.equal(runtimeDisposed, 0, 'Unreleased client still borrows runtime');
                    assert.match(failure.stack, /Network callers did not release|closed/);
                    assert.ok(reports.some(item => item.body.includes('Network callers did not release')));
                } else if (phase === 'module' || phase === 'account-module' || phase === 'connect') assert.equal(runtimeDisposed, 1, 'Runtime not reclaimed exactly once');
            }
            if (mode === 'failure') assert.ok(reports.some(item => item.body.includes('Original startup failure')), leaf + ': original failure lost');
            if (mode === 'stop-file-error') assert.ok(reports.some(item => item.body.includes('Stop file write failure')), leaf + ': stop write failure lost');
        }
        assert.equal(timers.size, 0, leaf + ': abandoned wait timer');
        assert.equal(host.listenerCount('SIGINT') + host.listenerCount('SIGTERM'), 0, leaf + ': signal listener leak');
        await operation;
    } finally {
        deadlines.forEach(deadline => deadline.close());
        allowExit = true;
        children.forEach(finish);
        while (deferred.length) deferred.shift()();
    }
}

async function run(root = __dirname) {
    const scenarios = [
        ['gateway_process_test.js', ['module', 'ready:gateway', 'ready:service', 'connect', 'request']],
        ['desktop_gateway_process_test.js', ['ready:gateway', 'ready:internal-service', 'ready:product-service', 'ready:client', 'completed:desktop']],
        ['account_service_process_test.js', ['ready:gateway', 'ready:account-first', 'ready:account-second']],
        ['account_recovery_process_test.js', ['proxy', 'ready:gateway', 'ready:account', 'ready:service', 'ready:luma', 'module', 'account-module', 'connect']]
    ];
    let checked = 0;
    for (const [leaf, phases] of scenarios) for (const phase of phases) for (const mode of ['SIGINT', 'SIGTERM', 'timeout']) {
        await probe(root, leaf, phase, mode); ++checked;
    }
    for (const [phase, id] of [['tls-secure', 303], ['tls-close', 303], ['plaintext', 304]]) {
        for (const mode of ['SIGINT', 'SIGTERM', 'timeout']) { await probe(root, 'gateway_process_test.js', phase, mode, id); ++checked; }
    }
    for (const leaf of ['gateway_process_test.js', 'desktop_gateway_process_test.js', 'account_service_process_test.js']) {
        await probe(root, leaf, '', 'normal', 305); ++checked;
    }
    for (const [leaf] of scenarios) for (const mode of ['failure', 'stop-file-error']) {
        await probe(root, leaf, 'ready:gateway', mode); ++checked;
    }
    await probe(root, 'gateway_process_test.js', '', 'early-exit', 304); ++checked;
    await probe(root, 'account_recovery_process_test.js', 'connect', 'release-timeout'); ++checked;
    console.log('SIGNAL_CANCELLATION_ASSERTIONS suites=4 checks=' + checked + ' PASS');
    return checked;
}

module.exports = { run };
if (require.main === module) { process.exitCode = 125; run(process.argv[2] || __dirname).then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 1; }); }