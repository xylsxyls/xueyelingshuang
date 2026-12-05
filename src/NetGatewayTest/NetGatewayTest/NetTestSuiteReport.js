'use strict';

// This is a report reader invoked AFTER the existing C++ batch owns/reaps a suite.
// It never starts a test, invents a successful row, or imports product code. The
// contracts describe the fixed arguments in NetTestBatch::catalog, not arbitrary
// standalone selections. Missing contracts fail closed when the catalog grows.
const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
const limit = 16 * 1024 * 1024;
const terminalPrefix = 'NET_TEST_REPORT ';

// JSON.parse alone silently accepts duplicate object keys. Check the JSON token
// stream as well, so a later PASS cannot overwrite an earlier FAIL in one object.
function parse(text) {
    assert.equal(typeof text, 'string');
    assert.ok(text.length && Buffer.byteLength(text) <= limit, 'Empty or oversized report');
    const value = JSON.parse(text);
    let at = 0;
    const space = () => { while (/\s/.test(text[at] || '') && at < text.length) ++at; };
    const string = () => {
        const begin = at++;
        while (at < text.length) {
            if (text[at++] === '"') return JSON.parse(text.slice(begin, at));
            if (text[at - 1] === '\\') ++at;
        }
        throw Error('Unterminated JSON string');
    };
    const visit = depth => {
        assert.ok(depth < 128, 'Report nesting exceeds bound');
        space();
        if (text[at] === '"') { string(); return; }
        if (text[at] !== '{' && text[at] !== '[') {
            while (at < text.length && !/[\s,}\]]/.test(text[at])) ++at;
            return;
        }
        const object = text[at++] === '{', close = object ? '}' : ']';
        const keys = new Set();
        space();
        if (text[at] === close) { ++at; return; }
        for (;;) {
            space();
            if (object) {
                const key = string();
                assert.ok(!keys.has(key), 'Duplicate JSON key: ' + key); keys.add(key);
                space(); ++at; // Colon syntax has already been checked by JSON.parse.
            }
            visit(depth + 1); space();
            if (text[at++] === close) return;
        }
    };
    visit(0);
    return value;
}

function clean(value) {
    if (!value || typeof value !== 'object') return;
    for (const [key, field] of Object.entries(value)) {
        if (['error', 'cleanupError', 'failure'].includes(key)) assert.ok(!field, key + ': ' + field);
        if (['state', 'status'].includes(key)) assert.ok(!['FAIL', 'CANCELLED', 'NOT_RUN', 'SKIP', 'SKIPPED', 'RUNNING'].includes(field), 'Nonpassing terminal: ' + field);
        if (['failed', 'notRun', 'cancelled', 'skipped'].includes(key)) assert.equal(field, 0, key);
        if (['pass', 'passed'].includes(key) && typeof field === 'boolean') assert.equal(field, true, key);
        if (key === 'complete') assert.equal(field, true, key);
        clean(field);
    }
}

function equalFields(record, expected) {
    assert.ok(record && typeof record === 'object' && !Array.isArray(record), 'Expected report object');
    for (const [key, value] of Object.entries(expected)) assert.deepEqual(record[key], value, 'Terminal field: ' + key);
}

// Expected identities come from this independently reviewed contract. Never use
// the report's own expected/total/selected fields to decide which rows are due.
function exactRows(rows, expected, key = row => row.id, pass = row => row.state === 'PASS') {
    assert.ok(Array.isArray(rows) && rows.length > 0, 'No completed cases');
    assert.equal(rows.length, expected.length, 'Missing or additional case');
    const observed = rows.map(key);
    assert.equal(new Set(observed.map(value => JSON.stringify(value))).size, rows.length, 'Duplicate case identity');
    assert.deepEqual(observed.map(value => JSON.stringify(value)).sort(), expected.map(value => JSON.stringify(value)).sort(), 'Selected case identities');
    rows.forEach(row => assert.ok(pass(row), 'Case is not PASS: ' + JSON.stringify(key(row))));
}

const range = (first, count) => Array.from({ length: count }, (_, index) => first + index);
const contracts = Object.create(null);
function contract(name, file, check) { contracts[name] = { file, check }; }
function single(name, expected) {
    contract(name, name + '/result.json', value => equalFields(value, { pass: true, ...expected }));
}
function terminal(name, ids, reportedName = name) {
    contract(name, null, value => {
        equalFields(value, { suite: reportedName, complete: true }); exactRows(value.rows, ids);
    });
}

terminal('recovery-callback', range(1, 21));
terminal('performance-assertions', [1]);
terminal('deadline-assertions', [1, 2, 3, 4]);
// schedule and peer-host are explicit row contracts; their producers retain
// ownership of detailed assertions and append rows only after actual completion.
terminal('schedule', [
    ...['NetWxClient', 'NetWxGatewaySocket'].map(name => 'timer:' + name),
    ...['arrival', 'control'].flatMap(phase => [60999, 61000, 61001].map(at => 'heartbeat:' + phase + ':' + at)),
    ...['arrival', 'decode', 'callback'].flatMap(phase => [5999, 6000, 6001].map(at => 'directory:' + phase + ':' + at)),
    ...[64, 65, 130].flatMap(count => ['close', 'error'].map(event => 'tail:' + count + ':' + event)),
    ...['arrival', 'feed', 'progress', 'control', 'record', 'callback'].flatMap(phase => [4999, 5000, 5001].map(at => 'eof:' + phase + ':' + at)),
    ...[32, 64].flatMap(bits => ['success', 'write-error', 'flush-error', 'cancel-write', 'cancel-flush'].map(mode => 'file-borrow:' + bits + ':' + mode))
], 'wx-schedule');
contract('peer-host', 'peer-host.json', value => {
    equalFields(value, { pass: true, suite: 'peer-host', complete: true });
    exactRows(value.rows, ['raw-host-lifecycle', ...['late-timer', 'fired-timer', 'data-callback'].flatMap(mode =>
        [-1, 0, 1].filter(boundary => mode !== 'fired-timer' || boundary !== -1).flatMap(boundary =>
            [0, -7].map(reason => 'drain:' + mode + ':' + boundary + ':' + reason)))]);
});

const processHostNames = [
    'flat WeChat sample packs every asset without replacing existing output',
    'Account fixture imports without a repository SDK',
    'Account constants follow the selected SDK and reject invalid metadata',
    'desktop cleanup waits for pipe close after direct exit', 'fragmented complete readiness identity', 'UTF8 split across pipe writes',
    'record observer installed after child exit', 'record split across pipe writes',
    'missing record and readiness rejected', 'unterminated record rejected', 'malformed record rejected',
    'duplicate record rejected', 'spawn failure rejects all observations', 'existing evidence cannot be overwritten',
    'report write failure is not success',
    ...['second-open', 'first-flow', 'second-flow'].map(fault => 'partial file flow releases real file handles ' + fault),
    'private cancellation crosses a nested Node host before exit',
    ...['SIGINT', 'SIGTERM'].map(signal => 'host cancellation reaps owned children ' + signal)
];
contract('process-host', 'process-host/result.json', value => {
    equalFields(value, { pass: true }); exactRows(value.results, processHostNames, row => row.name);
});
const integrityNames = [
    'service READY identity and PID reuse',
    'exact fixture aliases retain selfcheck',
    'fixture control root and inherited scope',
    ...['owned', 'inherited', 'busy', 'missing'].map(mode => 'POSIX scope owner ' + mode),
    ...['success', 'late-result', 'cancel-result', 'cancel-cleanup', 'unresponsive-close', 'missing-helper', 'config-write', 'late-connect', 'cancel-connect'].map(mode => 'wx smoke ' + mode),
    'TLS report setup ownership', 'empty one-way performance selection',
    ...[0, 4, 10, 100].map(value => 'builder original deadline elapsed=' + value),
    'builder disposal before send',
    ...['success', 'ninth-timeout', 'wrong-rejection', 'cancel-timeout'].map(mode => 'channel capacity ' + mode),
    ...['duplicate', 'frame', 'close'].map(event => 'sticky callback ' + event),
    ...['release', 'stop', 'report', 'unconfirmed'].map(mode => 'sender cleanup ' + mode),
    'unsettled Node main exits as failure',
    ...['ready', 'result', 'frame', 'closed'].map(event => 'sticky peer callback ' + event),
    'batch report contract rejection matrix'
];
contract('test-integrity', null, value => {
    equalFields(value, { suite: 'TEST_INTEGRITY', failed: 0, tests: integrityNames.length });
    exactRows(value.rows, integrityNames, row => row.name);
});
contract('performance-configuration', 'performance-configuration/configuration-results.json', value => {
    equalFields(value, { complete: true, passed: true });
    exactRows(value.cases, [1, 4].flatMap(s => s === 1 ? [4].flatMap(w => ['send', 'post'].map(m => [s, w, 4, m])) :
        [4, 1, 2].flatMap(p => ['send', 'post'].map(m => [s, 64, p, m]))), row => [row.sessions, row.window, row.workers, row.method]);
    exactRows(value.cases, range(1, 8));
});
contract('tls', 'tls.json', value => {
    equalFields(value, { passed: 18, failed: 0 }); exactRows(value.cases, range(201, 18));
});
contract('gateway-admission', 'gateway-admission.json', value => {
    equalFields(value, { passed: 5, failed: 0, notRun: 0, cancelled: 0 }); exactRows(value.cases, range(301, 5));
});
contract('identity', 'identity/result.json', value => {
    equalFields(value, { total: 4, pass: 4 });
    exactRows(value.results, ['bootstrap', 'restart', 'delete-and-rebuild', 'reject-corruption-without-overwrite'], row => row.case, row => row.pass === true);
});
for (const [name, id] of [['desktop-roundtrip', 61], ['file-roundtrip', 68]]) {
    contract(name, name + '.json', value => exactRows(value.cases, [id]));
}
single('link', { requestHigh: '81234567', requestLow: '89abcdef', unregisteredServiceRejected: true });
contract('service', 'service/result.json', value => {
    equalFields(value, { pass: true, instances: 2, simultaneousClients: 2, independentInstancesBothServed: true,
        nativePublicNetSenderThroughClientGateway: true, nativePayloadSize: 65537, forgedGrantDisconnected: true,
        forgedGrantObserverChecks: 9, healthyClientAfterBadPeer: true });
    const refusal = value.forgedGrantServerObserved;
    equalFields(refusal, { reason: -2, inputBytes: 36 });
    assert.ok(typeof refusal.peer === 'string' && /^[1-9][0-9]*$/.test(refusal.peer), 'Missing real server peer identity');
});
single('internal_service', { outgoingTlsGenerations: 2, outgoingPayloadSizes: [65537, 78644], inboundAfterOutgoingClose: true, publicInternalServiceDenied: true });
single('managed_service', { clients: 2, instances: 1, sizes: [65537, 262144], independentGatewayAndTwoServiceProcesses: true,
    realChildRequestWithNonzeroForeignParent: true, rootContextAndResponseIdsPreserved: true, healthySecondRootAfterFirstRootClose: true });
single('compression', { rawBytesEachDirection: 65537, negotiated: true, originalBusinessBytes: true });
single('mesh', { nodes: 2, pinnedForwardClients: 8, reverseOnSameNodeLink: true, publicMeshOpenDenied: true,
    remoteServiceCrashClosedOldGenerations: true, healthyReverseAfterFault: true, explicitlyCreatedFreshTlsClientAfterFault: true,
    noBusinessReplay: true, gatewayRestartDiscoversServiceUsingOnlyPersistedCache: true, corruptCacheFallsBackToAuthenticatedSeed: true });
single('slow_channel', { sameServiceProcess: true, sharedNodeLink: true, stalledTerminalCallbacks: 1, allClientsReleased: true });
single('service_capacity', { capacity: 8, overflowRejected: true, retainedClients: 7, replacementClients: 5 });
single('managed_cancel', { cancelledCallbackExecutions: 0, subsequentRequestExecutions: 1, realIpcTcpWasm: true,
    dependencyInitiallyAbsent: true, lateDependencyRecoveredWithoutClientRestart: true,
    healthyRootProgressDuringCallbackBackpressure: true, overloadResult: 'BUSY; both clients stay connected' });
single('channel_capacity', { online: 40, negotiatedRequestLimit: 8, limitSource: 'service-fixture', ninthRequestRejected: true, remainingClientHealthy: true });
contract('window_rtt', 'window_rtt/result.json', value => {
    equalFields(value, { pass: true, injectedRttMs: 100 });
    exactRows(value.measurements, [65536, 1048576], row => row.windowBytes,
        row => Number.isFinite(row.elapsedMs) && row.elapsedMs > 0 && row.uploadBytes === 3145728 && row.downloadBytes === 3145728);
});
single('local', { path: ['endpoint', 'ProcessWork', 'NetClientManager', 'TCP', 'NetServerManager'], requestId: '8123456789abcdef',
    unregisteredServiceRejected: true, invalidArgumentsRejected: 6, serviceGrantCopyAudited: true, linkInputDrainAudited: true,
    senderLinkDrainAudited: true, linkOutputQueueAudited: true, linkAuthenticationAudited: true });
single('sender-facade', { fixedPid: true, discoveredPid: true, diagnosticOnly: false, payloadBytes: 65537,
    wrongTargetRejected: true, duplicateLaunchReused: true, reentrantDestroyRejected: true, recreateAfterDestroy: true });
for (const fault of ['entry', 'service']) single('recovery-' + fault, { actualOwnedProcessTerminated: fault,
    successfulBusinessGenerations: fault === 'service' ? 3 : 2, originalServiceRestartedAndUsedAgain: fault === 'service',
    nativePublicCAbiAutomaticallyRecovered: true, desktopPublicNetSenderAutomaticallyRecovered: true,
    dynamicNodePersistedByClientGateway: true, distinctTlsGenerations: true, noBusinessReplay: true,
    wxJsControllerRecoveredWithProtocolWasm: false, nativeClientsRequiredHostReconnect: false, sameMachineIndependentProcesses: true });
single('recovery-budget', { nativeBudget: '30 seconds', noServiceRegistered: true, noBusinessSubmitted: true });
contract('balanced-failover', 'balanced-failover/result.json', value => {
    equalFields(value, { status: 'PASS' });
    exactRows(value.results, ['service-only', 'gateway-and-service', 'silent-node-loss'], row => row.fault, row => row.status === 'PASS');
    for (const row of value.results) {
        equalFields(row, { migrants: 8, retainedHealthy: 4, capacityEach: 8, initialSurvivorOccupancy: [3, 1],
            sameCallerObjects: true, learnedNodesFromSingleSeed: true, newTlsGenerations: true,
            noBusinessReplay: true, healthyGenerationsPreserved: true, interruptedTerminals: Array(8).fill(1),
            heartbeatFallbackWithoutTcpNotification: row.fault === 'silent-node-loss' });
        const assigned = row.migratedToSurvivors;
        assert.ok(Array.isArray(assigned) && assigned.length === 2 &&
            assigned.every((count, i) => Number.isInteger(count) && count > 0 &&
                count + row.initialSurvivorOccupancy[i] <= row.capacityEach) && assigned[0] + assigned[1] === row.migrants &&
            Math.abs(assigned[0] + 3 - assigned[1] - 1) <= 2);
        assert.ok(Number.isFinite(row.automaticRecoveryMs) && row.automaticRecoveryMs >= 0);
        assert.ok(Number.isSafeInteger(row.initialRetryBeforeHealthyBaseline) && row.initialRetryBeforeHealthyBaseline >= 0);
    }
});
contract('directory-cache', 'directory-cache.json', value => {
    equalFields(value, { pass: true, nativeCacheParsedByWasm: true, fixedWidthBootPreserved: true,
        cacheRoundtrip: true, corruptedAndTruncatedRejected: true }); assert.ok(Number.isSafeInteger(value.nodes) && value.nodes > 0);
});
contract('peer-memory', 'peer-memory.json', value => {
    equalFields(value, { pass: true });
    exactRows(value.results, ['postRequest', 'sendRequest', 'postData', 'sendData', 'connectGateway', 'fileMetadata']
        .flatMap(method => [false, true].map(borrowed => [method, borrowed])), row => [row.method, row.borrowed], row => row.pass === true);
});
contract('account-bridge', 'account-bridge.json', value => {
    equalFields(value, { status: 'PASS', checks: 49 });
    assert.ok([32, 64].includes(value.bits));
    equalFields(value.account, { bits: value.bits }); equalFields(value.peer, { bits: value.bits });
    assert.equal(Object.hasOwn(value, 'fileOnlyHost'), false, 'Batch selects the ordinary independent-module bridge');
});
contract('luma-account', 'luma-account/result.json', value => {
    equalFields(value, { pass: true, product: 101, ordinaryVipLevel: 0, realServices: true,
        passwordOperationsRejectForgery: true, registration: true, logoutAndLogin: true });
    assert.equal(typeof value.gui, 'boolean');
});
contract('wx', 'wx/report.json', value => {
    equalFields(value, { state: 'PASS', tlsConnections: 1, receivedBytes: 65584, requests: 1 });
    for (const key of ['peerTlsError', 'disconnectError', 'closeError']) assert.ok(!value[key], key);
    if (value.exceptions !== undefined) assert.ok(Array.isArray(value.exceptions) && value.exceptions.length === 0, 'Uncaught mini-program exceptions');
    equalFields(value.app, { state: 'PASS' }); exactRows(value.app.cases, [400, 401]);
    equalFields(value.app.cases.find(row => row.id === 401), { bytes: 65536 });
});
contract('wx-host', 'wx-host.json', value => {
    equalFields(value, { pass: true, moduleLoads: 1, tlsConnections: 1, requests: 1, bytes: 65584 });
    equalFields(value.app, { state: 'PASS' }); exactRows(value.app.cases, [400, 401]);
});
contract('file-host', 'file-host.json', value => {
    const expected = [];
    for (const direction of [1, 2]) for (const batch of [false, true]) {
        expected.push([direction, batch, 'transfer']);
        expected.push([direction, batch, 'cancel during host read settles directly after close']);
        expected.push([direction, batch, 'host filesystem failure retains cause after close']);
        if (direction === 2) expected.push([direction, batch, 'cancel during final ' + (batch ? 'close' : 'flush') + ' prevents publication']);
    }
    for (const phase of ['read', 'data', 'ack', 'flush', 'close', 'commit', 'write', 'write-start', 'cancel-write-start']) {
        for (const elapsed of phase === 'cancel-write-start' ? [0] : [999, 1000, 1001]) expected.push(['file deadline ' + phase, elapsed]);
    }
    exactRows(value.cases, expected, row => row.name && row.name.startsWith('file deadline ') ?
        [row.name, row.elapsed] : [row.direction, row.batch, row.name || 'transfer']);
});
// These legacy objects represent one integrated scenario. Their evidence fields
// are completion witnesses; check counts remain diagnostics, not case totals.
contract('peer-contract', 'peer-contract.json', value => {
    equalFields(value, { status: 'PASS' });
    assert.ok([32, 64].includes(value.bits));
    assert.ok(Number.isSafeInteger(value.checks) && value.checks > 0);
    assert.ok(Number.isSafeInteger(value.sockets) && value.sockets > 0 && value.sockets === value.disposed);
    assert.ok(Number.isSafeInteger(value.writes) && value.writes > 0);
    assert.ok(value.sdk && value.sdk.bits === value.bits);
});
contract('peer-file-host', 'peer-file-host.json', value => {
    equalFields(value, { status: 'PASS', stage: 'complete', checks: 1022, fileLoads: 1, dynamicAttempts: 0, senderRegistrations: 1004 });
    assert.ok([32, 64].includes(value.bits) && Number.isSafeInteger(value.tableLength) && value.tableLength > 0);
    assert.ok(value.sdk && value.sdk.bits === value.bits);
});
contract('sender-delivery', 'sender-delivery/result.json', value => {
    equalFields(value, { status: 'PASS', requestBytes: 65537 });
    assert.ok(Number.isSafeInteger(value.checks) && value.checks > 0 &&
        Number.isSafeInteger(value.rawWriteCalls) && value.rawWriteCalls > 0 && Number.isSafeInteger(value.rawBytes) && value.rawBytes > 0);
    const expected = ['post-copy-deferred', 'send-raw-handoff', 'send-backpressure', 'concurrent-post', 'bounded-queue',
        'cancel-before-progress', 'callback-rejection', 'original-deadline', 'close-wakes-send', 'unique-terminals',
        'unstaged-stream-expiry-no-late-send', 'submission-order-vs-reservation', 'post-send-post-order'];
    exactRows(value.coverage, expected, item => item, () => true);
});
contract('sender-failure-integrity', 'sender-failure-integrity/result.json', value => equalFields(value, { status: 'PASS', checks: 17,
    coverage: 'Actual generated sender, two owned fixtures, log failure, first cause, joined cleanup and ten result status/body controls' }));
contract('peer-exchange', 'peer-exchange/result.json', value => {
    exactRows(value, [0], () => 0, row => row.status === 'PASS' && row.authenticatedRoundTrips === 3);
    equalFields(value[0], { platforms: [1, 2, 3], clients: 3, payloadBytesEachDirection: 65537 });
    equalFields(value[0].application, { authenticatedRoundTrips: 2, builderCancellation: true, nativeRecovery: true, staleFileGenerationRejected: true });
});
contract('history', 'history/result.json', value => {
    equalFields(value, { status: 'PASS', authenticatedRejectedOpens: 8193, obsoleteCloseCreditAndEventIgnored: true, futureChannelRejected: true });
});
contract('cluster', 'cluster/result.json', value => {
    equalFields(value, { pass: true, resourceErrors: 0 });
    equalFields(value.plan, { execute: true, runtime: 'network', nodes: 3, clients: 8, rounds: 100, durationSeconds: 0 });
    equalFields(value.statistics, { rounds: 100, attempted: 800 });
    assert.ok(value.statistics.received > 0 && value.statistics.received + value.statistics.interrupted === 800);
    assert.ok(Number.isSafeInteger(value.resourceSamples) && value.resourceSamples > 0);
    assert.ok(Array.isArray(value.serviceReceipts) && value.serviceReceipts.length === 3 &&
        value.serviceReceipts.every(count => Number.isSafeInteger(count) && count > 0));
});

// Compare the actual C++ catalog against the separately maintained report rules.
function validateCatalog(names) {
    assert.ok(Array.isArray(names) && names.length > 0, 'No JS suites in the selected batch catalog');
    assert.ok(names.every(name => typeof name === 'string' && name.length), 'Invalid suite name');
    assert.equal(new Set(names).size, names.length, 'Duplicate JS suite registration');
    assert.deepEqual(names.slice().sort(), Object.keys(contracts).sort(), 'JS suite/report contracts must correspond exactly');
    return true;
}

function validateValue(suite, value) {
    assert.ok(Object.hasOwn(contracts, suite), 'No terminal report contract: ' + suite);
    clean(value); contracts[suite].check(value); return true;
}

function validateText(suite, text, expectedGui) {
    let payload = text;
    if (contracts[suite] && contracts[suite].file === null && suite !== 'test-integrity') {
        const lines = text.replace(/\r\n/g, '\n').trimEnd().split('\n');
        const records = lines.filter(line => line.startsWith(terminalPrefix));
        assert.equal(records.length, 1, 'Need exactly one terminal report');
        assert.equal(lines[lines.length - 1], records[0], 'Terminal report must be the final record');
        payload = records[0].slice(terminalPrefix.length);
    }
    const value = parse(payload);
    if (expectedGui !== undefined) assert.equal(value.gui, expectedGui, 'GUI result must match the batch selection');
    return validateValue(suite, value);
}

function validateFile(suite, output, read = file => {
    assert.ok(fs.statSync(file).isFile() && fs.statSync(file).size <= limit, 'Invalid report file');
    return fs.readFileSync(file, 'utf8');
}, expectedGui) {
    assert.ok(Object.hasOwn(contracts, suite), 'No terminal report contract: ' + suite);
    const descriptor = contracts[suite];
    return validateText(suite, read(path.join(output, descriptor.file || suite + '.log')), expectedGui);
}

module.exports = { validateCatalog, validateValue, validateText, validateFile };
if (require.main === module) {
    try {
        if (process.argv[2] === '--catalog') {
            validateCatalog(process.argv.slice(3));
            process.stdout.write('JS_REPORT_CATALOG_PASS\n');
        } else {
            const gui = process.argv[2] === 'luma-account';
            assert.equal(process.argv.length, gui ? 5 : 4, 'Expected suite, exclusive output and selected GUI mode');
            if (gui) assert.ok(['--gui', '--no-gui'].includes(process.argv[4]));
            assert.ok(path.isAbsolute(process.argv[3]));
            validateFile(process.argv[2], process.argv[3], undefined, gui ? process.argv[4] === '--gui' : undefined);
            process.stdout.write('JS_REPORT_PASS ' + process.argv[2] + '\n');
        }
    } catch (error) { console.error('Suite report rejected: ' + error.message); process.exitCode = 1; }
}