'use strict';
const Deadline = require('./NetTestDeadline');

// Production JS/Wasm + real TCP + independent gateway + two real IPC service processes.
// The host implements the TCPSocket callback surface; it is not a WeChat GUI run.
const fs = require('fs');
const path = require('path');
const net = require('net');
const crypto = require('crypto');
const { performance } = require('perf_hooks');
const { start } = require('./local_link_gateway_process_test');
const { NetInterfaceRuntime } = require('./NetInterfaceRuntime');
const { createWxClient } = require('./NetWxClient');
const { NetWxGatewaySocket } = require('./NetWxGatewaySocket');
const { NetInterfaceMessage } = require('./NetInterfaceMessage');

function check(value, message) { if (!value) throw new Error(message); }

// stdout来自本轮真实网关，wireHex是发送前保存的完整额度正文；成功返回匹配连接的拒绝证据，否则null。
function forgedGrantEvidence(stdout, wireHex) {
    if (!/^(?:[0-9a-f]{2})+$/.test(wireHex)) return null;
    const closes = [...stdout.matchAll(/^FIXTURE_CLOSED peer=(\d+) reason=(-?\d+)\r?$/gm)];
    const refused = closes.filter(row => row[2] === '-2');
    if (refused.length !== 1 || refused[0][1] === '0') return null;
    const terminal = refused[0];
    if (closes.filter(row => row[1] === terminal[1]).length !== 1) return null;
    const inputs = [...stdout.matchAll(/^FIXTURE_CREDIT peer=(\d+) product=(\d+) request=(\d+) size=(\d+) bytes=([0-9a-f]*)\r?$/gm)]
        .filter(row => row[1] === terminal[1]);
    if (inputs.length !== 1) return null;
    const input = inputs[0];
    if (input.index >= terminal.index || input[2] !== '0' || input[3] !== '0' ||
        Number(input[4]) !== wireHex.length / 2 || input[5] !== wireHex) return null;
    return { peer: terminal[1], reason: -2, inputBytes: wireHex.length / 2 };
}

// 无网络反例验证观察器：输入、次序、身份和原因缺一不可；返回实际检查数。
function checkForgedGrantObserver() {
    const input = 'FIXTURE_CREDIT peer=7 product=0 request=0 size=2 bytes=0102\n';
    const closed = 'FIXTURE_CLOSED peer=7 reason=-2\n';
    check(forgedGrantEvidence(input + closed, '0102'), 'Valid server refusal evidence rejected');
    const invalid = [closed, input, closed + input, input + closed + closed,
        input + closed.replace('peer=7', 'peer=8'), input + closed.replace('reason=-2', 'reason=0'),
        input + closed.replace('reason=-2', 'reason=-9'), input.replace('0102', '0103') + closed];
    for (const trace of invalid) check(!forgedGrantEvidence(trace, '0102'), 'Unrelated EOF or wrong grant evidence accepted');
    return 1 + invalid.length;
}

async function rejectForgedGrant(runtime, port, deadline) {
    await deadline.wait(runtime.prepare());
    const socket = new NetWxGatewaySocket(runtime, { serviceId: 1, clock: () => performance.now(), createSocket: () => new TcpSocketHost() });
    let attacked = false;
    let wireHex = null;
    let timer;
    try {
        return await deadline.wait(new Promise((resolve, reject) => {
            timer = setTimeout(() => reject(new Error('Gateway did not reject an unsolicited credit grant')), 5000);
            socket.onError(() => resolve(attacked ? wireHex : null));
            socket.onClose(() => resolve(attacked ? wireHex : null));
            socket.onMessage(() => reject(new Error('Service sent business ciphertext before any TLS ClientHello')));
            socket.onConnect(() => {
                const message = new NetInterfaceMessage(runtime);
                try {
                    // Neither endpoint has sent any business TLS byte. There is no outstanding byte to grant.
                    const channel = new Uint8Array(8);
                    channel[0] = 1;
                    const amount = new Uint8Array(4);
                    amount[0] = 1;
                    message.setValue(0, 9, 2, channel);
                    message.setValue(0, 14, 1, amount);
                    const wire = message.encode();
                    wireHex = Buffer.from(wire).toString('hex');
                    attacked = socket.link.sendControl([5, 0, 0, 0, 0x4e470005], wire);
                    check(attacked, 'Forged credit fixture was not sent');
                    socket.schedule(0);
                } catch (error) { reject(error); }
                finally { message.dispose(); }
            });
            socket.connect({ address: '127.0.0.1', port });
        }));
    } finally { clearTimeout(timer); socket.close(); }
}

class TcpSocketHost {
    constructor() { this.listeners = {}; this.socket = null; }
    onConnect(callback) { this.listeners.connect = callback; }
    onMessage(callback) { this.listeners.message = callback; }
    onError(callback) { this.listeners.error = callback; }
    onClose(callback) { this.listeners.close = callback; }
    offConnect() { delete this.listeners.connect; }
    offMessage() { delete this.listeners.message; }
    offError() { delete this.listeners.error; }
    offClose() { delete this.listeners.close; }
    connect(options) {
        this.socket = net.createConnection({ host: options.address, port: options.port });
        this.socket.on('connect', () => { if (this.listeners.connect) this.listeners.connect(); });
        this.socket.on('data', bytes => { if (this.listeners.message) this.listeners.message({ message: Uint8Array.from(bytes).buffer }); });
        this.socket.on('error', error => { if (this.listeners.error) this.listeners.error({ errMsg: error.message }); });
        this.socket.on('close', () => { if (this.listeners.close) this.listeners.close(); });
    }
    write(bytes) { this.socket.write(Buffer.from(bytes)); }
    close() { if (this.socket) this.socket.destroy(); }
}

async function main() {
    const observerChecks = checkForgedGrantObserver();
    const options = {};
    for (const argument of process.argv.slice(2)) {
        const split = argument.indexOf('=');
        check(split > 0, 'Expected --name=value');
        options[argument.slice(0, split)] = argument.slice(split + 1);
    }
    for (const key of ['--server', '--module', '--output']) check(options[key], 'Missing ' + key);
    check(Boolean(options['--client']) === Boolean(options['--test']), 'Supply both --client and --test for the desktop path');
    const output = path.resolve(options['--output']);
    check(!fs.existsSync(output), 'Use a fresh owned output directory');
    fs.mkdirSync(output, { recursive: true });
    let report;
    let failure;
    const children = [];
    const deadline = new Deadline(18000, "service_gateway test");
    // 所有启动均属于本轮；超时或取消后不得在清理快照之外新增子进程。
    const ownedStart = (...parameters) => { deadline.check(); return start(...parameters); };
    const clients = [];
    try {
        const modulePath = path.resolve(options['--module']);
        const runtime = await deadline.wait(NetInterfaceRuntime.load(require(modulePath), {
            randomSource: size => Promise.resolve(Uint8Array.from(crypto.randomBytes(size))),
            moduleOptions: { noInitialRun: true, wasmBinary: require('./read_wasm').readWasm(modulePath) }
        }));
        const serverPath = path.resolve(options['--server']);
        const serverStop = path.join(output, 'server.stop');
        const server = ownedStart(serverPath, ['--protocol=3', '--listen=127.0.0.1', '--port=0',
            '--identity-directory=' + path.join(output, 'identity'), '--stop-file=' + serverStop, '--run-for-ms=20000'],
            'server', output, /GATEWAY_READY port=(\d+) pid=(\d+)/, { ...process.env, NET_GATEWAY_TEST_CREDIT_AUDIT: '1' });
        children.push(server);
        let evidence;
        await (async () => {
            const serverReady = await deadline.wait(server.ready);
            const port = Number(serverReady[1]);
            const services = [];
            for (let index = 0; index < 2; ++index) {
                const stop = path.join(output, 'service-' + index + '.stop');
                const service = ownedStart(serverPath, ['--self-test-service=' + serverReady[2], '--stop-file=' + stop, '--run-for-ms=20000'],
                    'service-' + index, output, /SERVICE_PROBE_READY pid=(\d+)/);
                service.stop = stop;
                services.push(service);
                children.push(service);
                await deadline.wait(service.ready);
            }
            const storage = new Map();
            const wxHost = { createTCPSocket: () => new TcpSocketHost(), getPerformance: () => performance,
                getStorageSync: key => storage.get(key), setStorageSync: (key, value) => storage.set(key, value) };
            for (let index = 0; index < 2; ++index) {
                const client = createWxClient(runtime, { protocol: 3, serviceId: 1, address: '127.0.0.1', port }, wxHost);
                clients.push(client);
                await deadline.wait(client.connect());
            }
            let desktop;
            let clientGateway;
            let clientStop;
            if (options['--client']) {
                clientStop = path.join(output, 'client.stop');
                clientGateway = ownedStart(path.resolve(options['--client']), ['--protocol=3', '--address=127.0.0.1', '--port=' + port,
                    '--cache-file=' + path.join(output, 'client-nodes.cache'),
                    '--stop-file=' + clientStop, '--run-for-ms=18000'], 'client', output, /CLIENT_STACK_STARTED pid=(\d+)/);
                children.push(clientGateway);
                const connected = await deadline.wait(clientGateway.ready);
                desktop = ownedStart(path.resolve(options['--test']), ['--service-client-test=' + connected[1]], 'desktop-endpoint', output,
                    /DESKTOP_SERVICE_CLIENT_PASS/);
                children.push(desktop);
            }
            const payloads = [new Uint8Array(262144), new Uint8Array(65537)];
            for (let index = 0; index < payloads.length; ++index) {
                for (let offset = 0; offset < payloads[index].length; ++offset) payloads[index][offset] = (offset * 13 + index * 79) & 255;
            }
            const requests = clients.map((client, index) => client.request(1, 0x7345, payloads[index], 10000));
            check(requests[0].requestId.join(':') === requests[1].requestId.join(':'), 'Test did not exercise equal per-client request IDs');
            const replies = await deadline.wait(Promise.all(requests));
            for (let index = 0; index < replies.length; ++index) {
                check(Buffer.from(replies[index]).equals(Buffer.from(payloads[index])), 'End-to-end RPC payload crossed clients or changed');
            }
            const forgedWire = await deadline.wait(rejectForgedGrant(runtime, port, deadline));
            check(forgedWire, 'The bad connection ended before the forged grant was queued');
            const healthy = await deadline.wait(clients[0].request(1, 0x7345, new Uint8Array([0, 255, 7]), 5000));
            check(Buffer.from(healthy).equals(Buffer.from([0, 255, 7])), 'Bad-client grant tore down a healthy service/client');
            if (desktop) {
                const tested = await deadline.wait(desktop.completed);
                check(tested.code === 0 && /DESKTOP_SERVICE_CLIENT_PASS/.test(tested.stdout), 'Native public NetSender service client failed');
                fs.writeFileSync(clientStop, '');
                check((await deadline.wait(clientGateway.completed)).code === 0, 'Client gateway did not stop normally');
            }
            for (const client of clients) client.dispose();
            for (const service of services) fs.writeFileSync(service.stop, '');
            const stopped = await deadline.wait(Promise.all(services.map(service => service.completed)));
            check(stopped.every(value => value.code === 0 && !value.signal && /SERVICE_PROBE_ECHO/.test(value.stdout)),
                'Both registered instances did not serve a real request or failed shutdown');
            fs.writeFileSync(serverStop, '');
            const ended = await deadline.wait(server.completed);
            check(ended.code === 0 && !ended.signal, 'Gateway did not stop normally');
            const refused = forgedGrantEvidence(ended.stdout, forgedWire);
            check(refused, 'Real gateway must receive the exact forged grant and close that peer once with NI_PROTOCOL_ERROR');
            evidence = { pass: true, instances: 2, simultaneousClients: 2, sameRequestIds: requests[0].requestId,
                sizes: payloads.map(bytes => bytes.length), protocol: 'production Wasm management TLS + endpoint TLS + TCP + ProcessWork',
                host: 'Node TCPSocket callback adapter; not WeChat GUI', independentInstancesBothServed: true,
                nativePublicNetSenderThroughClientGateway: Boolean(desktop), nativePayloadSize: desktop ? 65537 : 0 };
            evidence.forgedGrantDisconnected = true;
            evidence.forgedGrantServerObserved = refused;
            evidence.forgedGrantObserverChecks = observerChecks;
            evidence.healthyClientAfterBadPeer = true;
        })();
        report = JSON.stringify(evidence, null, 2);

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
    console.log('Wasm endpoint TLS -> actual gateway -> two ProcessWork service instances: PASS');
}

module.exports = { TcpSocketHost };
if (require.main === module) { process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || String(error)); process.exitCode = 1; }); }