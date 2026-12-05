'use strict';

// Same executable source, linked separately against each SDK. Count only validated RPC replies.
const fs = require('fs');
const path = require('path');
const assert = require('assert').strict;
const { start } = require('./local_link_gateway_process_test');
const validate = require('./NetPerformanceAssertions');
const Deadline = require('./NetTestDeadline');

// Match the native decimal parser; an explicitly empty or malformed value is not a default.
function readRpcConfiguration(environment, producers) {
    assert.ok(producers === 1 || producers === 4, 'RPC producers must be 1 or 4');
    const number = (name, fallback) => {
        const text = environment[name];
        if (text === undefined) return fallback;
        assert.ok(typeof text === 'string' && /^[0-9]+$/.test(text), 'Invalid ' + name);
        const value = Number(text);
        assert.ok(Number.isSafeInteger(value) && value <= 0xffffffff, 'Invalid ' + name);
        return value;
    };
    const sessions = number('NET_GATEWAY_PERF_SESSIONS', 1);
    const window = number('NET_GATEWAY_PERF_WINDOW', 128);
    assert.ok((sessions === 1 || sessions === 4) && sessions <= producers, 'Invalid session count for selected producers');
    assert.ok(window >= producers && window <= 128, 'Invalid RPC window for selected producers');
    return { sessions, window };
}

async function run(arguments_, environment = process.env, functionalOnly = false) {
    const options = {};
    for (const argument of arguments_) {
        const split = argument.indexOf('=');
        assert.ok(split > 0);
        const key = argument.slice(0, split);
        assert.ok(['--server', '--client', '--output', '--sizes', '--count', '--repeats', '--producers', '--methods'].includes(key) && !Object.prototype.hasOwnProperty.call(options, key));
        assert.ok(argument.length > split + 1, 'Empty option: ' + key);
        options[key] = argument.slice(split + 1);
    }
    for (const key of ['--server', '--client', '--output']) assert.ok(path.isAbsolute(options[key] || ''), key);
    const list = (key, fallback, allowed) => {
        const values = (options[key] || fallback).split(',');
        assert.ok(values.length && values.every(value => allowed.includes(value)) && new Set(values).size === values.length, key);
        return values;
    };
    const sizes = list('--sizes', '6,1024,65536,1048560', ['0', '6', '1024', '65536', '1048560']).map(Number);
    const producers = list('--producers', '1,4', ['1', '4']).map(Number);
    const methods = list('--methods', 'send,post', ['send', 'post']);
    const count = Number(options['--count'] || '256');
    const repeats = Number(options['--repeats'] || '3');
    assert.ok(Number.isInteger(count) && count >= 8 && count <= 100000);
    assert.ok(Number.isInteger(repeats) && repeats >= 1 && repeats <= 9);
    const configurations = new Map(producers.map(threads => [threads, readRpcConfiguration(environment, threads)]));
    const output = path.resolve(options['--output']);
    assert.ok(!fs.existsSync(output), 'Use a fresh isolated output');
    fs.mkdirSync(output, { recursive: true });
    const results = [];
    const failures = [];
    let cancelled = false, activeRound;
    const cancel = () => { cancelled = true; if (activeRound) activeRound.close(); };
    process.on('SIGINT', cancel);
    process.on('SIGTERM', cancel);
    try {
        rounds: for (let repeat = 0; repeat < repeats; ++repeat) {
            for (const size of sizes) for (const threads of producers) for (const method of methods) {
                if (cancelled) break rounds;
                const requests = size >= 1048560 ? Math.min(count, 32) : (size >= 65536 ? Math.min(count, 256) : count);
                const warmup = size >= 65536 ? 8 : 64;
                const { sessions, window } = configurations.get(threads);
                const warmupTotal = warmup * sessions;
                const directory = path.join(output, `${repeat}-${size}-${threads}-${method}`);
                fs.mkdirSync(directory);
                const children = [];
                const round = new Deadline(functionalOnly ? 12000 : 160000, 'Performance round');
                activeRound = round;
                let roundResult, roundFailure;
                try {
                    await (async () => {
                        round.check();
                        const server = start(options['--server'], ['--protocol=3', '--listen=127.0.0.1', '--port=0',
                            '--identity-directory=' + path.join(directory, 'identity'), '--stop-file=' + path.join(directory, 'server.stop'),
                            '--run-for-ms=150000'], 'server', directory, /GATEWAY_READY port=(\d+) pid=(\d+)/);
                        children.push(server);
                        const ready = await round.wait(server.ready);
                        assert.equal(Number(ready[2]), server.child.pid, 'Gateway readiness belongs to the owned child');
                        round.check();
                        const service = start(options['--server'], ['--self-test-service=' + ready[2],
                            '--stop-file=' + path.join(directory, 'service.stop'), '--run-for-ms=150000'],
                            'service', directory, /SERVICE_PROBE_READY pid=/, { NET_GATEWAY_RPC_SUMMARY: '1' });
                        children.push(service);
                        await round.wait(service.ready);
                        const parameters = [ready[1], String(size), String(requests), String(threads), method];
                        if (/^NetGatewayTest(?:[0-9]+(?:[.][0-9]+)*)?(?:[.]exe)?$/i.test(path.basename(options['--client']))) {
                            parameters.unshift('--gateway-performance');
                        }
                        round.check();
                        const client = start(options['--client'], parameters, 'client', directory, /PERFORMANCE_RESULT /,
                            Object.assign({}, environment, { NET_GATEWAY_PERF_SESSIONS: String(sessions), NET_GATEWAY_PERF_WINDOW: String(window) }));
                        children.push(client);
                        const completed = await round.wait(client.completed);
                        assert.equal(completed.code, 0, completed.stderr || completed.stdout);
                        assert.equal(completed.signal, null);
                        const configurations = [...completed.stdout.matchAll(/^PERFORMANCE_CONFIGURATION (.+)\r?$/gm)];
                        assert.equal(configurations.length, 1, 'Exactly one verified worker configuration');
                        const configuration = JSON.parse(configurations[0][1]);
                        const workers = environment.NET_GATEWAY_PERF_WORKERS === undefined ? 4 : Number(environment.NET_GATEWAY_PERF_WORKERS);
                        assert.equal(configuration.workers, workers);
                        assert.equal(configuration.sessions, sessions);
                        assert.equal(configuration.parallel, method === 'send' ? 1 : 0);
                        assert.equal(configuration.activeWorkers, method === 'send' ? Math.min(workers, sessions) : 1);
                        assert.equal(configuration.verified, 1);
                        const match = /^PERFORMANCE_RESULT (.+)$/m.exec(completed.stdout);
                        assert.ok(match, 'No complete performance record');
                        const result = JSON.parse(match[1]);
                        validate.rpc(result, { count: requests, bodyBytes: size, producers: threads, method });
                        assert.equal(result.window, window, 'RPC slots use the selected window');
                        const handshakes = [...completed.stdout.matchAll(/^PERFORMANCE_READY (.+)\r?$/gm)].map(value => JSON.parse(value[1]));
                        assert.equal(handshakes.length, sessions, 'Every selected session completed a real handshake');
                        for (const handshake of handshakes) {
                            assert.equal(handshake.window, window);
                            assert.equal(handshake.negotiatedWindow, window);
                            assert.ok(Number.isSafeInteger(handshake.maxChunk) && handshake.maxChunk > 0 && handshake.maxChunk <= 65536);
                        }
                        assert.equal((completed.stdout.match(/^PERFORMANCE_RESULT /gm) || []).length, 1);
                        // Stop service first so its terminal callback remains part of the validation.
                        fs.writeFileSync(path.join(directory, 'service.stop'), 'stop');
                        const stoppedService = await round.wait(service.completed);
                        assert.equal(stoppedService.code, 0, stoppedService.stderr);
                        assert.equal(stoppedService.signal, null);
                        validate.rpcService(stoppedService.stdout, requests + warmupTotal, size);
                        fs.writeFileSync(path.join(directory, 'server.stop'), 'stop');
                        assert.equal((await round.wait(server.completed)).code, 0);
                        Object.assign(result, { repeat, serverReceivedBodyBytes: requests * size, serverSentBodyBytes: requests * size,
                            serverRequests: requests, serverResponses: requests, warmupRequestsExcluded: warmupTotal,
                            warmupRequestsPerSession: warmup, sessions, rpcActiveSessions: 1, idleSessionsDuringMeasurement: sessions - 1,
                            workers, activeWorkers: configuration.activeWorkers, sessionHandshakes: handshakes, serviceTotalResponses: requests + warmupTotal,
                            serviceTotalBodyBytes: (requests + warmupTotal) * size,
                            measurementScope: 'RPC requests use only the primary session; additional sessions warm up independently and remain idle during measurement.',
                            totalBodyBytesBothDirections: requests * size * 2, window: result.window,
                            compression: { request: false, responseWhitelist: true, responseMessageType: 0x7345,
                                note: 'Response compression is conditional on size and savings; small replies remain uncompressed.' } });
                        roundResult = result;
                    })();
                } catch (error) {
                    roundFailure = { repeat, bodyBytes: size, producers: threads, method, requests, sessions, window,
                        error: String(error.stack || error) };
                    failures.push(roundFailure);
                    console.error(`FAILED body=${size} producers=${threads} ${method}: ${error.message || error}`);
                } finally {
                    round.close();
                    const cleanup = [];
                    let cleanupError;
                    for (const item of children) {
                        try { item.cancel(); } catch (error) { cleanupError = cleanupError || error; }
                    }
                    await Promise.all(children.map(async item => {
                        try {
                            const result = await item.completed;
                            cleanup.push({ pid: item.child.pid, code: result.code, signal: result.signal });
                            assert.ok(item.child.exitCode !== null || item.child.signalCode !== null, 'Owned process still alive after completion');
                            assert.equal(result.code, 0, 'Owned process did not finish cleanly');
                            assert.equal(result.signal, null);
                        } catch (error) { cleanupError = cleanupError || error; }
                    }));
                    if (cleanupError) {
                        if (roundFailure) roundFailure.cleanupError = String(cleanupError.stack || cleanupError);
                        else {
                            roundFailure = { repeat, bodyBytes: size, producers: threads, method, requests, sessions, window,
                                error: String(cleanupError.stack || cleanupError) };
                            failures.push(roundFailure);
                        }
                    }
                    if (cancelled && !roundFailure) {
                        roundFailure = { repeat, bodyBytes: size, producers: threads, method, requests, sessions, window,
                            error: 'Performance round cancelled during cleanup' };
                        failures.push(roundFailure);
                    }
                    if (roundResult && !roundFailure) {
                        Object.assign(roundResult, { cleanup, cleanShutdown: true });
                        results.push(roundResult);
                        console.log(functionalOnly ? `RPC_CONFIGURATION sessions=${sessions} window=${window} producers=${threads} ${method} PASS` :
                            `${repeat} body=${size} producers=${threads} ${method}: ${roundResult.requestsPerSecond} validated RPC/s on one active session (${sessions - 1} warmed idle sessions)`);
                    }
                    fs.writeFileSync(path.join(output, 'results.json'), JSON.stringify({ complete: false, results, failures }, null, 2));
                    activeRound = null;
                }
            }
        }
    } finally {
        if (activeRound) activeRound.close();
        process.off('SIGINT', cancel);
        process.off('SIGTERM', cancel);
    }
    const summaries = functionalOnly ? [] : validate.summarize(results,
        ['bodyBytes', 'producers', 'method', 'requests', 'sessions', 'window', 'workers', 'activeWorkers', 'rpcActiveSessions'], 'requestsPerSecond');
    const report = { complete: true, passed: failures.length === 0 && !cancelled, functionalOnly, cancelled,
        measurementScope: 'Validated RPCs on the primary session including scheduling; additional sessions are warmed then idle. No multi-active-session throughput or stability claim.',
        summaries, results, failures };
    fs.writeFileSync(path.join(output, 'results.json'), JSON.stringify(report, null, 2));
    return report;
}

module.exports = { run, readRpcConfiguration };
if (require.main === module) run(process.argv.slice(2)).then(report => {
    if (!report.passed) process.exitCode = 1;
}).catch(error => { console.error(error.stack || error); process.exitCode = 1; });