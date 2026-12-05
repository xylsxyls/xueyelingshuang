'use strict';

// Small real gateway/service regression. Native replies, handshake records and owned
// process exits are required; this is a functional check, not a performance comparison.
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const performance = require('./gateway_performance_test');

async function run(arguments_ = process.argv.slice(2)) {
    const options = {};
    for (const argument of arguments_) {
        const split = argument.indexOf('=');
        const key = argument.slice(0, split);
        assert.ok(split > 0 && ['--server', '--client', '--output'].includes(key) && !Object.hasOwn(options, key), 'Invalid option: ' + argument);
        const value = argument.slice(split + 1);
        assert.ok(path.isAbsolute(value), 'An absolute path is required: ' + key);
        options[key] = value;
    }
    for (const key of ['--server', '--client', '--output']) assert.ok(options[key], 'Missing ' + key);
    assert.match(path.basename(options['--client']), /^NetGatewayTest(?:[0-9]+(?:[.][0-9]+)*)?(?:[.]exe)?$/i,
        'Use the current full NetGatewayTest executable and its --gateway-performance entry');
    const output = options['--output'];
    assert.ok(!fs.existsSync(output), 'Use a fresh owned output directory');
    const sha256 = filename => crypto.createHash('sha256').update(fs.readFileSync(filename)).digest('hex');
    const report = { functionalOnly: true, complete: false, passed: false,
        server: options['--server'], client: options['--client'],
        serverSha256: sha256(options['--server']), clientSha256: sha256(options['--client']),
        scope: 'Eight validated RPCs on the primary session per case; other sessions are warmed then idle. No throughput or stability conclusion.',
        cases: [] };
    fs.mkdirSync(output, { recursive: true });
    const save = () => fs.writeFileSync(path.join(output, 'configuration-results.json'), JSON.stringify(report, null, 2));
    for (const [sessions, window, workers] of [[1, 4, 4], [4, 64, 4], [4, 64, 1], [4, 64, 2]]) {
        const directory = path.join(output, 'sessions-' + sessions + '-window-' + window + '-workers-' + workers);
        const environment = Object.assign({}, process.env, { NET_GATEWAY_PERF_SESSIONS: String(sessions),
            NET_GATEWAY_PERF_WINDOW: String(window), NET_GATEWAY_PERF_WORKERS: String(workers), NET_GATEWAY_PERF_QUEUE_INITIAL: '128',
            NET_GATEWAY_PERF_OWNER_CPU: undefined, NET_GATEWAY_PERF_PRODUCER_CPU: undefined });
        let result, failure;
        try {
            result = await performance.run(['--server=' + options['--server'], '--client=' + options['--client'],
                '--output=' + directory, '--sizes=6', '--count=8', '--repeats=1', '--producers=4', '--methods=send,post'], environment, true);
        } catch (error) { failure = error; }
        for (const method of ['send', 'post']) {
            const entry = { id: report.cases.length + 1, sessions, window, workers, method, producers: 4, requests: 8, state: 'FAIL' };
            try {
                if (failure) throw failure;
                assert.ok(result && result.complete && result.functionalOnly);
                assert.deepEqual(result.summaries, [], 'Functional checks must not publish performance summaries');
                const matching = result.results.filter(item => item.method === method);
                const errors = result.failures.filter(item => item.method === method);
                assert.equal(errors.length, 0, JSON.stringify(errors));
                assert.equal(matching.length, 1, 'Exactly one complete sample per configuration');
                const sample = matching[0];
                assert.equal(sample.window, window);
                assert.equal(sample.sessions, sessions);
                assert.equal(sample.workers, workers);
                assert.equal(sample.activeWorkers, method === 'send' ? Math.min(workers, sessions) : 1);
                assert.equal(sample.requests, 8);
                assert.equal(sample.responses, 8);
                assert.equal(sample.bodyBytes, 6);
                assert.equal(sample.clientSentBodyBytes, 48);
                assert.equal(sample.clientReceivedBodyBytes, 48);
                assert.deepEqual(sample.producerReceived, [2, 2, 2, 2]);
                assert.equal(sample.sessionHandshakes.length, sessions);
                for (const handshake of sample.sessionHandshakes) {
                    assert.equal(handshake.window, window);
                    assert.equal(handshake.negotiatedWindow, window);
                    assert.ok(handshake.maxChunk > 0);
                }
                assert.equal(sample.rpcActiveSessions, 1);
                assert.equal(sample.idleSessionsDuringMeasurement, sessions - 1);
                assert.equal(sample.warmupRequestsPerSession, 64);
                assert.equal(sample.warmupRequestsExcluded, 64 * sessions);
                assert.equal(sample.serviceTotalResponses, sessions === 1 ? 72 : 264);
                assert.equal(sample.serviceTotalBodyBytes, sessions === 1 ? 432 : 1584);
                assert.equal(sample.cleanShutdown, true);
                assert.equal(sample.cleanup.length, 3);
                assert.equal(new Set(sample.cleanup.map(child => child.pid)).size, 3);
                for (const child of sample.cleanup) {
                    assert.ok(Number.isSafeInteger(child.pid) && child.pid > 0);
                    assert.equal(child.code, 0);
                    assert.equal(child.signal, null);
                }
                Object.assign(entry, { state: 'PASS', activeWorkers: sample.activeWorkers, producerReceived: sample.producerReceived,
                    sessionHandshakes: sample.sessionHandshakes, serviceTotalResponses: sample.serviceTotalResponses,
                    serviceTotalBodyBytes: sample.serviceTotalBodyBytes, cleanup: sample.cleanup });
            } catch (error) { entry.error = String(error.stack || error); }
            report.cases.push(entry);
            save();
        }
        if (result && result.cancelled) break;
    }
    report.complete = true;
    report.passed = report.cases.length === 8 && report.cases.every(entry => entry.state === 'PASS');
    save();
    console.log('PERFORMANCE_CONFIGURATION_TEST cases=' + report.cases.length + ' ' + (report.passed ? 'PASS' : 'FAIL'));
    return report;
}

module.exports = { run };
if (require.main === module) run().then(report => { if (!report.passed) process.exitCode = 1; })
    .catch(error => { console.error(error.stack || error); process.exitCode = 1; });