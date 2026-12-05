'use strict';

// 执行真实套件源码，只替换外部进程、文件和Wasm边界；迟到就绪模拟超时后的异步完成。
// 此白盒回归不冒称真实进程/网络运行；真实套件仍由原生批次独立运行。
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { EventEmitter } = require('node:events');
const Deadline = require('./NetTestDeadline');

const suites = ['channel_capacity', 'compression_gateway', 'internal_service_gateway', 'service_gateway',
    'sender_c_api', 'slow_channel', 'window_rtt', 'recovery_budget', 'client_recovery', 'mesh_gateway',
    'managed_service_gateway', 'managed_cancel', 'local_link_gateway', 'balanced_failover']
    .map(name => name + '_process_test.js').concat(['cluster_stress_test.js', 'NetGatewayProcessTests.js']);

async function probe(filename, mode, phase, writeFailure = false) {
    let source = fs.readFileSync(filename, 'utf8');
    // Import main without the CLI error handler changing the real runner's exitCode.
    source = source.replace(/^(?:if \(require\.main === module\) )?\{? ?(?:process[.]exitCode = 125; )?main\(\).*$/m, '');
    source += '\nmodule.exports.probeMain = main; module.exports.probeRequestId = [1, 0];';
    const deadlines = [], children = [], reports = [];
    const endpoints = [];
    const reportFault = new Error('Injected owned report write failure');
    const sampling = phase.startsWith('sample');
    const clientsAtFault = phase === 'balanced-clients';
    const cleanupOnly = phase === 'cluster-cleanup';
    const receipts = ['', ''];
    let runtimeDisposed = 0, writes = 0;
    let release, reached = false, stopped = false, lateStarts = 0, lateClients = 0;
    const pending = new Promise(resolve => { release = resolve; });
    class ObservedDeadline extends Deadline {
        constructor(ms, label) { super(ms, label); deadlines.push(this); }
    }
    const runtime = { hosts: new Set(), dispose() { ++runtimeDisposed; if (cleanupOnly) { reached = true; throw reportFault; } }, prepare: async () => {} };
    const createClient = () => {
        if (stopped) ++lateClients;
        if (!sampling && !clientsAtFault && !cleanupOnly) throw new Error('Probe ends at client creation');
        const client = { released: false, connect: async () => { if (clientsAtFault) { reached = true; await pending; } }, dispose() { client.released = true; },
            request(_product, type, payload) {
                if (cleanupOnly) {
                    const op = type === 0x7345 ? Buffer.from(payload).readUInt32BE(4) : type - 0x40000000;
                    receipts[op % 2] += 'SERVICE_PROBE_ECHO pid=8 size=' + payload.length + ' op=' + op + '\n';
                    const reply = Promise.resolve(payload);
                    reply.requestId = scriptModule.exports.probeRequestId;
                    return reply;
                }
                const pending = new Promise(() => {}); pending.requestId = scriptModule.exports.probeRequestId; return pending; } };
        endpoints.push(client); return client;
    };
    const start = (executable, args, name) => {
        if (stopped) ++lateStarts;
        const child = { stdout: new EventEmitter(), exitCode: null, signalCode: null, pid: 12345,
            kill() { child.exitCode = 0; return true; } };
        children.push(child);
        if (name.startsWith('invalid-')) {
            child.exitCode = 2;
            return { child, cancel: () => child.kill(), ready: Promise.resolve([]), completed: Promise.resolve({ code: 2, signal: null,
                stdout: '', stderr: 'Legacy gateway mode has been removed' }) };
        }
        // A readiness producer is intentionally independent of cleanup. The suite must revoke its continuation.
        let ready;
        if (phase === 'module' || sampling || clientsAtFault || cleanupOnly) ready = Promise.resolve(['READY', '1234', '12345']);
        else if (!reached) { reached = true; ready = pending; }
        else ready = Promise.reject(new Error('Probe ends after a forbidden late launch'));
        ready.catch(() => {});
        return { child, cancel: () => child.kill(), ready, get completed() {
            return Promise.resolve({ code: 0, signal: null, stdout: cleanupOnly && name.startsWith('service-') ?
                receipts[Number(name.slice(8))] : '', stderr: '' });
        } };
    };
    const files = { existsSync: () => false, mkdirSync() {}, readFileSync: () => Buffer.alloc(0),
        writeFileSync(file, body) {
            if (writeFailure && file.endsWith('client-observations.json')) throw reportFault;
            if (sampling && file.endsWith('resources.json') && ++writes >= (phase === 'sample-interval' ? 2 : 1)) throw reportFault;
            reports.push({ file, body });
        }, unlinkSync() {} };
    const scriptModule = { exports: {} };
    const requireProbe = name => {
        if (name === 'fs' || name === 'node:fs') return files;
        if (sampling && name === 'child_process') return { execFile(executable, args, options, callback) {
            reached = true;
            setImmediate(() => callback(null, '[]'));
        } };
        if (name === './NetTestDeadline') return ObservedDeadline;
        if (name === './local_link_gateway_process_test' || name === './NetTestProcessHost') return { start };
        if (name === './service_gateway_process_test') return { TcpSocketHost: class {} };
        if (name === './NetInterfaceRuntime') {
            const load = async () => { if (phase === 'module') { reached = true; await pending; } return runtime; };
            return { NetInterfaceRuntime: { load }, NetPeerRuntime: { load } };
        }
        if (name.endsWith('/NetWxClient')) return { createServiceClient: createClient, createWxClient: createClient };
        if (name === './read_wasm') return { readWasm: () => Buffer.alloc(0) };
        if (name === './NetGatewayFixture') return { scope() {}, verify() {} };
        if (name.startsWith('./NetInterface') || name === './NetWxGatewaySocket') return {};
        if (path.isAbsolute(name)) return Object.assign(() => {}, { sdk: { bits: 32 } });
        return require(name);
    };
    requireProbe.main = {};
    const argv = ['node', filename, '--server=' + path.resolve('probe-server'), '--module=' + path.resolve('probe-module'),
        '--output=' + path.resolve('probe-output')];
    const leaf = path.basename(filename);
    if (['sender_c_api_process_test.js', 'local_link_gateway_process_test.js', 'client_recovery_process_test.js'].includes(leaf)) {
        argv.push('--client=' + path.resolve('NetGatewayTestClient.exe'), '--test=' + path.resolve('probe-test'));
    }
    if (leaf === 'recovery_budget_process_test.js') argv.push('--test=' + path.resolve('probe-test'));
    if (leaf === 'sender_c_api_process_test.js' || leaf === 'local_link_gateway_process_test.js') argv.splice(3, 1);
    if (leaf === 'cluster_stress_test.js') argv.push('--run', '--runtime=' + (sampling || cleanupOnly ? 'network' : 'interface'));
    if (cleanupOnly) argv.push('--nodes=2', '--clients=2', '--rounds=2', '--churn=0');
    if (leaf === 'NetGatewayProcessTests.js') argv.splice(2, argv.length - 2,
        path.resolve('probe-server'), path.resolve('probe-module'), path.resolve('probe-output'));
    vm.runInNewContext(source, { require: requireProbe, module: scriptModule, Buffer, Uint8Array, DataView,
        process: { argv, platform: cleanupOnly ? 'linux' : sampling ? 'win32' : process.platform, env: {}, memoryUsage: () => ({}) },
        console: { log() {}, error() {} }, __dirname: path.dirname(filename),
        setTimeout(callback) { return setImmediate(callback); }, clearTimeout(id) { clearImmediate(id); },
        setInterval(callback) { return sampling ? setImmediate(callback) : null; }, clearInterval(id) { clearImmediate(id); } }, { filename });
    let settled = false, failure;
    const operation = scriptModule.exports.probeMain().then(() => { settled = true; }, error => { settled = true; failure = error; });
    try {
        for (let turn = 0; turn < 50 && !reached && !settled; ++turn) await new Promise(resolve => setImmediate(resolve));
        assert.equal(reached, true, leaf + ': pause point ' + phase + ' did not run: ' + failure);
        if (cleanupOnly) {
            await operation;
            assert.match(String(failure && failure.stack), /Injected owned report write failure/);
            assert.equal(runtimeDisposed, 1);
            assert.equal(reports.some(item => item.file.endsWith('result.json')), false);
            assert.ok(reports.some(item => item.file.endsWith('failure.json') && JSON.parse(item.body).pass === false));
            assert.ok(children.every(child => child.exitCode === 0));
            return;
        }
        if (!sampling) stopped = true;
        assert.equal(deadlines.length, 1, leaf + ': expected one shared deadline');
        if (!sampling) { if (mode === 'timeout') deadlines[0].expire(); else deadlines[0].close(); }
        for (let turn = 0; turn < 50 && !settled; ++turn) await new Promise(resolve => setImmediate(resolve));
        assert.equal(settled, true, leaf + ': timeout/cancel did not settle main before late completion');
        assert.ok(failure, leaf + ': deadline reported success');
        if (sampling) {
            stopped = true;
            assert.equal(failure, reportFault, 'Sampling must propagate the original report error');
            assert.equal(runtimeDisposed, 1);
            assert.equal(endpoints.length, 8);
            assert.ok(endpoints.every(client => client.released));
        } else {
            assert.match(failure.message, mode === 'timeout' ? /deadline exceeded/ : /closed/);
            if (writeFailure) {
                assert.ok(failure.cleanupErrors.includes(reportFault));
                assert.match(failure.stack, /Injected owned report write failure/);
                assert.equal(runtimeDisposed, 1);
                assert.equal(endpoints.length, 8);
                assert.ok(endpoints.every(client => client.released));
            }
        }
        assert.ok(children.every(child => child.exitCode !== null || child.signalCode !== null), leaf + ': owned child was not reclaimed');
        const count = children.length;
        release(['READY', '1234', '12345']);
        for (let turn = 0; turn < 50; ++turn) await new Promise(resolve => setImmediate(resolve));
        assert.equal(lateStarts, 0, leaf + ': child started after cleanup');
        assert.equal(lateClients, 0, leaf + ': endpoint created after cleanup');
        assert.equal(children.length, count, leaf + ': owned child set changed after cleanup');
        assert.ok(children.every(child => child.exitCode !== null || child.signalCode !== null), leaf + ': late live owned child');
        assert.ok(reports.every(item => !/"pass"\s*:\s*true|"status"\s*:\s*"PASS"/.test(String(item.body))), leaf + ': late success report');
        await operation;
    } finally {
        deadlines.forEach(deadline => deadline.close());
        release(['READY', '1234', '12345']);
    }
}

// 正常网络运行可能在空队列上close；显式保留延迟发送/回调以检查真实类的计时器撤销。
function checkDelayedSocket(filename) {
    const timers = new Map();
    let callbacks = 0, writes = 0, closed = 0;
    const scriptModule = { exports: {} };
    const requireProbe = name => name === './service_gateway_process_test' ? {
        TcpSocketHost: class { close() { ++closed; } write() { ++writes; } }
    } : name.startsWith('.') ? {} : require(name);
    let source = fs.readFileSync(filename, 'utf8').replace(/^(?:process[.]exitCode = 125; )?main\(\).*$/m, '');
    source += '\nmodule.exports = DelayedSocket;';
    vm.runInNewContext(source, { require: requireProbe, module: scriptModule,
        setTimeout(callback, ms) { assert.equal(ms, 50); const id = {}; timers.set(id, callback); return id; },
        clearTimeout(id) { timers.delete(id); } }, { filename });
    const socket = new scriptModule.exports();
    socket.write(Uint8Array.of(1, 2));
    socket.later(3, () => { ++callbacks; });
    assert.equal(timers.size, 2);
    assert.equal(socket.queued, 5);
    socket.close();
    assert.equal(timers.size, 0, 'DelayedSocket.close must cancel every live timer');
    assert.equal(socket.timers.size, 0);
    assert.equal(socket.queued, 0);
    for (const callback of timers.values()) callback();
    assert.equal(callbacks, 0);
    assert.equal(writes, 0);
    assert.equal(closed, 1);
}

async function run(root = __dirname) {
    let checked = 0;
    for (const name of suites) for (const mode of ['timeout', 'cancel']) {
        await probe(path.join(root, name), mode, 'ready'); ++checked;
        if (!['sender_c_api_process_test.js', 'local_link_gateway_process_test.js'].includes(name)) {
            await probe(path.join(root, name), mode, 'module'); ++checked;
        }
    }
    checkDelayedSocket(path.join(root, 'window_rtt_process_test.js')); ++checked;
    await probe(path.join(root, 'balanced_failover_process_test.js'), 'timeout', 'balanced-clients', true); ++checked;
    for (const phase of ['sample', 'sample-interval']) {
        await probe(path.join(root, 'cluster_stress_test.js'), 'report', phase); ++checked;
    }
    const cluster = path.join(root, 'cluster_stress_test.js');
    await probe(cluster, 'report', 'cluster-cleanup'); ++checked;
    const compiled = { exports: {} };
    const code = fs.readFileSync(cluster, 'utf8').replace(/^process[.]exitCode = 125; main\(\).*$/m, 'module.exports = verifyReceipts;');
    vm.runInNewContext(code, { module: compiled, require: name => name.startsWith('.') ? {} : require(name),
        Buffer, Uint8Array }, { filename: cluster });
    const receipt = id => 'SERVICE_PROBE_ECHO pid=8 size=1 op=' + id + '\n';
    assert.deepEqual(Array.from(compiled.exports([receipt(1), receipt(3)], [0, 1, 2, 1])), [1, 1]);
    assert.throws(() => compiled.exports([receipt(1), receipt(1) + receipt(3)], [0, 1, 2, 1]), /duplicate/);
    assert.throws(() => compiled.exports([receipt(1), receipt(2)], [0, 1, 2, 1]), /Missing service receipt/);
    ++checked;
    console.log('SUITE_DEADLINE_ASSERTIONS suites=' + suites.length + ' checks=' + checked + ' PASS');
    return checked;
}

module.exports = { run };
if (require.main === module) { process.exitCode = 125; run(process.argv[2] || __dirname).then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 1; }); }