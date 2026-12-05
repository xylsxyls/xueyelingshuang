'use strict';
const Deadline = require('./NetTestDeadline');

// Actual public C ABI and desktop NetSender survive entry-node loss without host-side reconnection.
const fs = require('fs');
const path = require('path');
const assert = require('assert').strict;
const crypto = require('crypto');
const { performance } = require('perf_hooks');
const { start } = require('./local_link_gateway_process_test');
const { NetInterfaceRuntime } = require('./NetInterfaceRuntime');
const { NetInterfaceDirectory } = require('./NetInterfaceDirectory');
const { createWxClient } = require('./NetWxClient');
const { TcpSocketHost } = require('./service_gateway_process_test');
const delay = milliseconds => new Promise(resolve => setTimeout(resolve, milliseconds));

// READY 必须来自持有的子进程；允许系统重用 PID，birth 保留原始十进制精度。
function serviceIdentity(pid, ready, previous) {
    assert.equal(ready[1], String(pid), 'READY must come from the owned service child');
    assert.match(ready[2], /^[1-9]\d*$/, 'READY must include a nonzero process birth');
    if (previous) {
        assert.ok(ready[1] !== previous.pid || ready[2] !== previous.birth, 'Restored service must have a new process identity');
    }
    return { pid: ready[1], birth: ready[2] };
}

async function main() {
    const options = {};
    for (const value of process.argv.slice(2)) {
        const split = value.indexOf('=');
        const name = value.slice(0, split);
        assert.ok(split > 0 && ['--server', '--client', '--test', '--module', '--output', '--fault', '--wx'].includes(name) && !options[name]);
        options[name] = value.slice(split + 1);
    }
    for (const key of ['--server', '--client', '--test', '--module', '--output']) assert.ok(options[key]);
    const fault = options['--fault'] || 'entry';
    assert.ok(['entry', 'service'].includes(fault));
    assert.ok(!options['--wx'] || options['--wx'] === '1');
    const includeWx = options['--wx'] === '1';
    const returnToOriginal = fault === 'service';
    const targetRounds = returnToOriginal ? 3 : 2;
    const output = path.resolve(options['--output']);
    assert.ok(!fs.existsSync(output), 'Use a fresh owned report directory');
    fs.mkdirSync(output, { recursive: true });
    let report;
    let failure;
    const children = [];
    const deadline = new Deadline(50000, "client_recovery test");
    // 所有启动均属于本轮；超时或取消后不得在清理快照之外新增子进程。
    const ownedStart = (...parameters) => { deadline.check(); return start(...parameters); };
    const run = (binary, args, name, ready) => {
        const entry = ownedStart(path.resolve(binary), args, name, output, ready);
        children.push(entry);
        return entry;
    };
    let wxClient;
    try {
        const modulePath = path.resolve(options['--module']);
        const runtime = await deadline.wait(NetInterfaceRuntime.load(require(modulePath), {
            randomSource: length => Promise.resolve(Uint8Array.from(crypto.randomBytes(length))),
            moduleOptions: { noInitialRun: true, wasmBinary: require('./read_wasm').readWasm(modulePath) }
        }));
        const gateway = (name, seed) => run(options['--server'], ['--protocol=3', '--listen=127.0.0.1', '--port=0',
            '--identity-directory=' + path.join(output, name + '-identity'), '--stop-file=' + path.join(output, name + '.stop'),
            '--run-for-ms=60000', ...(seed ? ['--seeds=127.0.0.1:' + seed] : [])], name, /GATEWAY_READY port=(\d+) pid=(\d+)/);
        const service = (name, pid) => run(options['--server'], ['--self-test-service=' + pid,
            '--stop-file=' + path.join(output, name + '.stop'), '--run-for-ms=60000'], name, /SERVICE_PROBE_READY pid=(\d+) birth=([1-9]\d*)/);
        await (async () => {
            const a = gateway('node-a');
            const readyA = await deadline.wait(a.ready);
            const serviceA = service('service-a', readyA[2]);
            const original = serviceIdentity(serviceA.child.pid, await deadline.wait(serviceA.ready));
            const clientCache = path.join(output, 'client-nodes.cache');
            const client = run(options['--client'], ['--protocol=3', '--address=127.0.0.1', '--port=' + readyA[1],
                '--cache-file=' + clientCache, '--stop-file=' + path.join(output, 'client.stop'), '--run-for-ms=60000'],
                'client-gateway', /CLIENT_STACK_STARTED pid=(\d+)/);
            const clientReady = await deadline.wait(client.ready);
            const native = run(options['--test'], [(returnToOriginal ? '--recovery-native-return=' : '--recovery-native=') + '127.0.0.1:' + readyA[1]], 'native-endpoint', /RECOVERY_ROUND count=1 /);
            const desktop = run(options['--test'], [(returnToOriginal ? '--recovery-desktop-return=' : '--recovery-desktop=') + clientReady[1]], 'desktop-endpoint', /RECOVERY_ROUND count=1 /);
            await deadline.wait(Promise.all([native.ready, desktop.ready]));
            let wxNodes = [];
            let wxClosed = 0;
            let wxGeneration = 0;
            if (includeWx) {
                const storage = new Map();
                wxClient = createWxClient(runtime, { protocol: 3, serviceId: 1, address: '127.0.0.1', port: Number(readyA[1]),
                    onNodes: (wire, points) => { wxNodes = points; }, onClose: error => { if (error) ++wxClosed; } },
                    { createTCPSocket: () => new TcpSocketHost(), getPerformance: () => performance,
                        getStorageSync: key => storage.get(key), setStorageSync: (key, value) => storage.set(key, value) });
                await deadline.wait(wxClient.connect());
                wxGeneration = wxClient.generation;
                const payload = new Uint8Array(65537).fill(0x41);
                const request = wxClient.request(1, 0x7345, payload, 10000);
                assert.deepEqual(request.requestId, [1, 0]);
                assert.ok(Buffer.from(await deadline.wait(request)).equals(Buffer.from(payload)));
            }
            const b = gateway('node-b', readyA[1]);
            const readyB = await deadline.wait(b.ready);
            const serviceB = service('service-b', readyB[2]);
            serviceIdentity(serviceB.child.pid, await deadline.wait(serviceB.ready));
            let cacheReady = false;
            const learnedBy = performance.now() + 12000;
            while ((!cacheReady || (includeWx && !wxNodes.some(point => point.port === Number(readyB[1])))) && performance.now() < learnedBy) {
                if (fs.existsSync(clientCache)) {
                    try {
                        const directory = new NetInterfaceDirectory(runtime, Uint8Array.from(fs.readFileSync(clientCache)), true);
                        try { cacheReady = directory.points().some(point => point.port === Number(readyB[1])); }
                        finally { directory.dispose(); }
                    } catch (_) { /* An atomic cache replacement may race a host read; poll the next snapshot. */ }
                }
                if (!cacheReady || (includeWx && !wxNodes.some(point => point.port === Number(readyB[1])))) await deadline.wait(delay(30));
            }
            assert.ok(performance.now() < learnedBy && cacheReady, 'Real NetClientManager did not authenticate and persist dynamic B');
            if (includeWx) assert.ok(wxNodes.some(point => point.port === Number(readyB[1])), 'Wasm client did not periodically discover B');
            await deadline.wait(delay(1000)); // Both public clients have the same bounded five-second roster refresh.
            const failed = fault === 'entry' ? a : serviceA;
            const faultAt = performance.now();
            failed.child.kill(); // Owned process only. Neither endpoint is recreated or manually reconnected.
            await deadline.wait(failed.completed);
            let endpoints;
            if (returnToOriginal) {
                const second = await deadline.wait(Promise.all([native.record('RECOVERY_SECOND_READY'), desktop.record('RECOVERY_SECOND_READY')]));
                assert.ok(second.every(value => Number.isSafeInteger(value.generation) && value.generation > 0 &&
                    Number.isSafeInteger(value.request) && value.request > 1), 'Missing second-generation successful business');
            } else {
                endpoints = await deadline.wait(Promise.all([native.completed, desktop.completed]));
            }
            const recoveryMilliseconds = Math.round(performance.now() - faultAt);
            assert.ok(recoveryMilliseconds < 10000, 'Transport close must not wait for the business idle timeout');
            if (includeWx) {
                const restoredBy = performance.now() + 10000;
                while ((!wxClient.ready || wxClient.generation <= wxGeneration) && performance.now() < restoredBy) await deadline.wait(delay(20));
                assert.ok(performance.now() < restoredBy && wxClient.ready && wxClient.generation > wxGeneration && wxClosed > 0, 'Wx controller did not automatically establish a new TLS generation');
                const payload = new Uint8Array(65539).fill(0x42);
                const request = wxClient.request(1, 0x7345, payload, 10000);
                assert.deepEqual(request.requestId, [1, 0]);
                assert.ok(Buffer.from(await deadline.wait(request)).equals(Buffer.from(payload)));
                wxGeneration = wxClient.generation;
            }
            await deadline.wait(serviceA.completed);
            let restoredService;
            if (returnToOriginal) {
                restoredService = service('service-a-restored', readyA[2]);
                serviceIdentity(restoredService.child.pid, await deadline.wait(restoredService.ready), original);
            }
            fs.writeFileSync(path.join(output, 'service-b.stop'), '');
            const servedB = await deadline.wait(serviceB.completed);
            assert.equal(servedB.code, 0);
            assert.equal((servedB.stdout.match(/SERVICE_PROBE_ECHO/g) || []).length, includeWx ? 3 : 2, 'B observed a replay or a missing new operation');
            if (returnToOriginal) {
                endpoints = await deadline.wait(Promise.all([native.completed, desktop.completed]));
                if (includeWx) {
                    const returnedBy = performance.now() + 10000;
                    while ((!wxClient.ready || wxClient.generation <= wxGeneration) && performance.now() < returnedBy) await deadline.wait(delay(20));
                    assert.ok(performance.now() < returnedBy && wxClient.ready && wxClient.generation > wxGeneration && wxClosed >= 2,
                        'The same Wx controller did not recover to the restored original service');
                    const payload = new Uint8Array(65541).fill(0x43);
                    const request = wxClient.request(1, 0x7345, payload, 10000);
                    assert.deepEqual(request.requestId, [1, 0]);
                    assert.ok(Buffer.from(await deadline.wait(request)).equals(Buffer.from(payload)));
                }
                fs.writeFileSync(path.join(output, 'service-a-restored.stop'), '');
                const returned = await deadline.wait(restoredService.completed);
                assert.equal(returned.code, 0, returned.stderr);
                assert.equal((returned.stdout.match(/SERVICE_PROBE_ECHO/g) || []).length, includeWx ? 3 : 2,
                    'Restored A observed an old replay or missed new business');
            }
            for (const entry of endpoints) {
                assert.equal(entry.code, 0, entry.stdout);
                assert.match(entry.stdout, /RECOVERY_CLIENT_PASS/);
                const rounds = [...entry.stdout.matchAll(/RECOVERY_ROUND count=(\d+) generation=(\d+) request=(\d+)/g)];
                assert.equal(rounds.length, targetRounds);
                assert.equal(rounds[0][3], '1');
                for (let index = 0; index < rounds.length; ++index) {
                    assert.equal(Number(rounds[index][1]), index + 1);
                    if (index !== 0) {
                        assert.ok(BigInt(rounds[index][2]) > BigInt(rounds[index - 1][2]));
                        assert.ok(BigInt(rounds[index][3]) > BigInt(rounds[index - 1][3]));
                    }
                }
            }
            if (wxClient) wxClient.dispose();
            fs.writeFileSync(path.join(output, 'client.stop'), '');
            fs.writeFileSync(path.join(output, 'node-b.stop'), '');
            assert.ok((await deadline.wait(Promise.all([client.completed, b.completed]))).every(result => result.code === 0));
            if (fault === 'service') {
                fs.writeFileSync(path.join(output, 'node-a.stop'), '');
                assert.equal((await deadline.wait(a.completed)).code, 0);
            }
            report = JSON.stringify({ pass: true, actualOwnedProcessTerminated: fault,
                nativePublicCAbiAutomaticallyRecovered: true, desktopPublicNetSenderAutomaticallyRecovered: true,
                dynamicNodePersistedByClientGateway: true, distinctTlsGenerations: true, noBusinessReplay: true,
                wxJsControllerRecoveredWithProtocolWasm: includeWx,
                recoveryMilliseconds, successfulBusinessGenerations: targetRounds,
                originalServiceRestartedAndUsedAgain: returnToOriginal,
                nativeClientsRequiredHostReconnect: false, sameMachineIndependentProcesses: true }, null, 2);
        })();

    } catch (error) {
        failure = error;
    }
    try {
        await Deadline.finish(deadline, [wxClient], children, failure);
    } catch (error) {
        fs.writeFileSync(path.join(output, 'failure.json'), JSON.stringify({ error: String(error.stack || error) }, null, 2));
        throw error;
    }
    fs.writeFileSync(path.join(output, 'result.json'), report);
    console.log('Native C ABI and desktop NetSender entry failover, discovery/cache and new TLS: PASS');
}

module.exports = { serviceIdentity };
if (require.main === module) {
    process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || String(error)); process.exitCode = 1; });
}
