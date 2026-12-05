'use strict';

// Real CLOSE then replacement OPEN while the service is at its declared limit.
// The pause gate holds only the owned probe's poll; IPC and gateway still run.
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const assert = require('node:assert/strict');
const { performance } = require('node:perf_hooks');
const { start } = require('./local_link_gateway_process_test');
const { TcpSocketHost } = require('./service_gateway_process_test');
const { NetInterfaceRuntime } = require('./NetInterfaceRuntime');
const { createServiceClient } = require('./NetWxClient');
const Deadline = require('./NetTestDeadline');
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));

async function main() {
    const args = Object.fromEntries(process.argv.slice(2).map(value => {
        const i = value.indexOf('='); assert.ok(i > 0); return [value.slice(0, i), value.slice(i + 1)];
    }));
    for (const key of ['--server', '--module', '--output']) assert.ok(args[key], key);
    const output = path.resolve(args['--output']);
    assert.ok(!fs.existsSync(output)); fs.mkdirSync(output, { recursive: true });
    let report;
    let failure;
    const children = [], clients = [];
    const deadline = new Deadline(18000, 'Service capacity test');
    const run = (name, options, ready) => {
        deadline.check();
        const item = start(path.resolve(args['--server']), options.concat([
            '--stop-file=' + path.join(output, name + '.stop'), '--run-for-ms=20000']), name, output, ready,
            { NET_GATEWAY_TEST_CHANNELS: '8' });
        children.push(item); return item;
    };
    try {
        await (async () => {
            const gateway = run('gateway', ['--protocol=3', '--listen=127.0.0.1', '--port=0',
                '--identity-directory=' + path.join(output, 'identity')], /GATEWAY_READY port=(\d+) pid=(\d+)/);
            const ready = await deadline.wait(gateway.ready);
            const service = run('service', ['--self-test-service=' + ready[2]], /SERVICE_PROBE_READY/);
            await deadline.wait(service.ready);
            const modulePath = path.resolve(args['--module']);
            const runtime = await deadline.wait(NetInterfaceRuntime.load(require(modulePath), {
                randomSource: size => Promise.resolve(Uint8Array.from(crypto.randomBytes(size))),
                moduleOptions: { noInitialRun: true, wasmBinary: require('./read_wasm').readWasm(modulePath) }
            }));
            const create = () => {
                deadline.check();
                const client = createServiceClient({ runtime, protocol: 3, autoReconnect: false,
                    serviceId: 1, address: '127.0.0.1', port: Number(ready[1]), platform: 2,
                    deviceId: Uint8Array.from(crypto.randomBytes(16)), clock: () => performance.now(),
                    createSocket: () => new TcpSocketHost() });
                clients.push(client); return client;
            };
            for (let i = 0; i < 8; ++i) await deadline.wait(create().connect());
            // The ninth real OPEN must fail with NI_NOT_FOUND while all eight service slots are occupied.
            // A missing capacity override would admit it and fail this independent boundary check.
            const overflow = create();
            try {
                await assert.rejects(deadline.wait(overflow.connect()), error => error.code === -8);
            } finally {
                overflow.dispose();
            }
            deadline.check();
            let previous = clients[0];
            for (let round = 0; round < 5; ++round) {
                deadline.check();
                const paused = new Promise(resolve => {
                    let text = '';
                    const onData = bytes => { text += bytes.toString(); if (text.includes('SERVICE_PROBE_PAUSED')) {
                        service.child.stdout.off('data', onData); resolve();
                    } };
                    service.child.stdout.on('data', onData);
                });
                const gate = path.join(output, 'service.stop.pause');
                fs.writeFileSync(gate, ''); await deadline.wait(paused);
                previous.dispose();
                await deadline.wait(delay(150));
                const replacement = create();
                const connected = replacement.connect();
                connected.catch(() => {});
                await deadline.wait(delay(300));
                fs.unlinkSync(gate);
                await deadline.wait(connected);
                const active = clients.filter(client => client.ready && !client.disposed);
                assert.equal(active.length, 8, 'The seven retained clients and one replacement must remain connected');
                for (const client of active) {
                    const body = Uint8Array.from(crypto.randomBytes(257));
                    assert.deepEqual(Buffer.from(await deadline.wait(client.request(1, 0x7345, body, 2000))), Buffer.from(body));
                }
                previous = replacement;
            }
            clients.forEach(client => client.dispose());
            fs.writeFileSync(path.join(output, 'service.stop'), '');
            const serviceStopped = await deadline.wait(service.completed);
            assert.ok(serviceStopped.code === 0 && !serviceStopped.signal, 'Healthy service must close before its gateway');
            fs.writeFileSync(path.join(output, 'gateway.stop'), '');
            const gatewayStopped = await deadline.wait(gateway.completed);
            assert.ok(gatewayStopped.code === 0 && !gatewayStopped.signal, 'Gateway must stop normally');
            report = JSON.stringify({ pass: true, capacity: 8, overflowRejected: true,
                retainedClients: 7, replacementClients: 5, host: 'Real IPC/TCP/Wasm; not WeChat GUI' }, null, 2);
        })();

    } catch (error) {
        failure = error;
    }
    try {
        await Deadline.finish(deadline, clients, children, failure);
    } catch (error) {
        fs.writeFileSync(path.join(output, 'failure.json'), JSON.stringify({ error: String(error.stack || error) }, null, 2));
        throw error;
    }
    fs.writeFileSync(path.join(output, 'result.json'), report);
    console.log('PASS service capacity CLOSE/OPEN handover preserves healthy clients');
}
process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 1; });