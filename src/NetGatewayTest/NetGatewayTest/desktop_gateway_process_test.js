'use strict';
const { createMysqlTestConfig } = require('./account_service_process_test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { performance } = require('node:perf_hooks');
const fixture = require('./NetGatewayFixture');
const { start: observe } = require('./NetTestProcessHost');
const { start: gatewayStart } = require('./local_link_gateway_process_test');
const NetTestDeadline = require('./NetTestDeadline');

async function bounded(promise, ms, label, deadline) {
    const local = new NetTestDeadline(ms, label);
    try { return await local.wait(deadline ? deadline.wait(promise) : promise); }
    finally { local.close(); }
}

async function main() {
    const options = {};
    for (const argument of process.argv.slice(2)) {
        const split = argument.indexOf('=');
        const key = split < 0 ? argument : argument.slice(0, split);
        const flag = key === '--instant' || key === '--files';
        if (!['--gateway', '--client-manager', '--probe', '--report', '--instant', '--files', '--account-server', '--mysql-config'].includes(key) ||
            Object.hasOwn(options, key) || (flag ? split >= 0 : split < 0 || !argument.slice(split + 1))) {
            throw new Error('Invalid argument: ' + argument);
        }
        options[key] = flag ? true : argument.slice(split + 1);
    }
    if (!options['--instant'] || ['--gateway', '--client-manager', '--probe', '--report']
        .some(key => !path.isAbsolute(options[key] || ''))) throw new Error('Absolute paths and --instant required');
    if (options['--account-server'] && (!path.isAbsolute(options['--account-server']) || options['--files'])) {
        throw new Error('Choose one route and an absolute AccountServer fixture path');
    }
    assert.ok(!fs.existsSync(options['--report']), 'Use a fresh report');
    const directory = options['--report'] + '.owned';
    fs.mkdirSync(directory);
    const children = [];
    const report = { engine: 'desktop IPC + NTW3 discovery + end-to-end service TLS', artifacts: directory, cases: [] };
    const deadline = new NetTestDeadline(90000, 'Desktop gateway process test');
    const wait = (pending, ms, label) => bounded(pending, ms, label, deadline);
    let cancelled = false;
    const cancel = () => {
        cancelled = true;
        deadline.close();
        for (const entry of children) if (entry.stopFile) {
            try { fs.writeFileSync(entry.stopFile, 'cancel'); } catch (error) { report.cleanupError = error.message; }
        }
    };
    process.on('SIGINT', cancel);
    process.on('SIGTERM', cancel);
    function start(executable, args, name, readiness, hasStop, manager = false) {
        deadline.check();
        const stopFile = hasStop ? path.join(directory, name + '.stop') : null;
        if (hasStop) args = args.concat(['--stop-file=' + stopFile, '--run-for-ms=30000']);
        fixture.scope(directory);
        fixture.verify(executable);
        deadline.check();
        const entry = (manager ? gatewayStart : observe)(executable, args, name, directory, readiness || /^NEVER_READY$/);
        entry.stopFile = stopFile;
        children.push(entry);
        return entry;
    }
    async function normalExit(entry, ms = 5000) {
        deadline.check();
        if (entry.stopFile) fs.writeFileSync(entry.stopFile, 'stop');
        const result = await wait(entry.completed, ms, 'owned process shutdown');
        assert.equal(result.code, 0, result.stdout + result.stderr);
        assert.equal(result.signal, null);
        return result;
    }
    const entry = { id: options['--files'] ? 68 : options['--account-server'] ? 67 : 61,
        name: options['--files'] ? 'Actual gateway upload/download and committed bytes' :
            options['--account-server'] ? 'Actual account register/query/payment/VIP round trips' : 'Actual desktop gateway and nested service round trip',
        state: 'NOT_RUN' };
    const began = performance.now();
    try {
        const gateway = start(options['--gateway'], ['--protocol=3', '--listen=127.0.0.1', '--port=0',
            '--identity-directory=' + path.join(directory, 'identity')], 'gateway', /^GATEWAY_READY port=(\d+) pid=(\d+)\r?$/m, true, true);
        const listening = await wait(gateway.ready, 10000, 'gateway ready');
        assert.equal(Number(listening[2]), gateway.child.pid);
        const common = options['--files'] ? null : options['--account-server'] ? start(options['--account-server'], [
            '--protocol=3', '--database=' + createMysqlTestConfig(options['--mysql-config'], path.join(directory, 'AccountServer.ini')),
            '--gateway-pid=' + gateway.child.pid], 'account', /^ACCOUNT_READY endpoint=(\d+) pid=(\d+)\r?$/m, true) :
            start(options['--probe'], ['--standalone-service=' + gateway.child.pid, '--service-product=0'],
                'internal-service', /^TEST_SERVICE_READY product=0\r?$/m, false);
        const service = options['--files'] ? start(options['--probe'], ['--file-service=' + gateway.child.pid],
            'file-service', /^FILE_SERVICE_READY\r?$/m, false) :
            start(options['--probe'], ['--standalone-service=' + gateway.child.pid, '--service-product=4'],
                'product-service', /^TEST_SERVICE_READY product=4\r?$/m, false);
        await wait(Promise.all(common ? [common.ready, service.ready] : [service.ready]), 10000, 'services ready');
        const client = start(options['--client-manager'], ['--protocol=3', '--address=127.0.0.1', '--port=' + listening[1],
            '--cache-file=' + path.join(directory, 'nodes.cache')], 'client', /^CLIENT_STACK_STARTED pid=(\d+)\r?$/m, true, true);
        const clientReady = await wait(client.ready, 10000, 'client ready');
        const clientState = await wait(client.record('CLIENT_STACK_STATE'), 1000, 'actual Manager identity');
        assert.equal(Number(clientReady[1]), clientState.pid);
        assert.ok(Number.isSafeInteger(clientState.pid) && clientState.pid > 0 && clientState.owned === true);
        for (const key of ['birth', 'guardBirth', 'launch', 'epoch']) {
            assert.match(clientState[key], /^[1-9][0-9]*$/);
            assert.ok(BigInt(clientState[key]) <= 0xffffffffffffffffn);
        }
        const desktop = start(options['--probe'],
            [(options['--files'] ? '--file-client=' : options['--account-server'] ? '--account-client=' : '--desktop-client=') + clientState.pid],
            'desktop', null, false);
        const result = await normalExit(desktop, options['--files'] ? 23000 : options['--account-server'] ? 18000 : 12000);
        assert.ok(result.stdout.includes(options['--files'] ? 'completed=2 bad=0' : options['--account-server'] ?
            'results=5 closes=1 bad=0' : 'code=0 results=1 closes=1 bad=0'));
        assert.equal(cancelled, false);
        if (common) await normalExit(common, 12000);
        await normalExit(service, 12000);
        await normalExit(client);
        await normalExit(gateway);
        deadline.check();
        entry.state = 'PASS';
    } catch (error) {
        entry.state = cancelled ? 'CANCELLED' : 'FAIL';
        entry.error = error.stack;
    } finally {
        deadline.close();
        for (const child of children) {
            try { child.cancel(); } catch (error) { report.cleanupError = error.message; }
        }
        await Promise.all(children.map(child => child.completed.catch(error => { report.cleanupError = error.message; })));
        if (cancelled && entry.state === 'PASS') entry.state = 'CANCELLED';
        process.off('SIGINT', cancel);
        process.off('SIGTERM', cancel);
        entry.elapsedMs = performance.now() - began;
        report.cases.push(entry);
        fs.writeFileSync(options['--report'], JSON.stringify(report, null, 2));
    }
    console.log(entry.id, entry.name, entry.state, entry.error || '');
    process.exitCode = entry.state === 'PASS' && !report.cleanupError ? 0 : 1;
}
process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack); process.exitCode = 2; });