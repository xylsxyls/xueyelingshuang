'use strict';

const fs = require('node:fs');
const path = require('node:path');
const net = require('node:net');
const tls = require('node:tls');
const { spawn } = require('node:child_process');
const { performance } = require('node:perf_hooks');
const { attachApplicationEcho } = require('./application_echo');

// All automation waits retain their original monotonic deadline and cancellation state.
async function waitAutomation(pending, end, signal) {
    const observed = Promise.resolve(pending);
    observed.catch(() => {});
    const check = () => {
        if (signal.aborted) throw new Error('Automation cancelled');
        if (performance.now() >= end) throw new Error('Automation deadline exceeded');
    };
    check();
    let timer;
    let abort;
    const failed = new Promise((resolve, reject) => {
        abort = () => reject(new Error('Automation cancelled'));
        signal.addEventListener('abort', abort, { once: true });
        timer = setTimeout(() => reject(new Error('Automation deadline exceeded')), Math.max(1, end - performance.now()));
    });
    try { const value = await Promise.race([observed, failed]); check(); return value; }
    finally { clearTimeout(timer); signal.removeEventListener('abort', abort); }
}

// Source assets stay flat; only the owned runtime output uses WeChat's required page layout.
function prepareSampleProject(project) {
    if (!path.isAbsolute(project) || !fs.statSync(project).isDirectory() || fs.readdirSync(project).length)
        throw new Error('Use an empty owned sample project directory');
    const files = [
        ['NetWxSampleApp.js', 'app.js'], ['NetWxSampleApp.json', 'app.json'],
        ['NetWxSamplePage.js', 'pages/index/index.js'], ['NetWxSamplePage.json', 'pages/index/index.json'],
        ['NetWxSamplePage.wxml', 'pages/index/index.wxml'], ['NetWxSamplePage.wxss', 'pages/index/index.wxss']
    ];
    for (const [source] of files) if (!fs.statSync(path.join(__dirname, source)).isFile()) throw new Error('Missing sample asset: ' + source);
    fs.mkdirSync(path.join(project, 'pages/index'), { recursive: true });
    for (const [source, target] of files) fs.copyFileSync(path.join(__dirname, source), path.join(project, target), fs.constants.COPYFILE_EXCL);
}

async function main() {
    const args = {};
    const keys = new Set(['--module', '--output', '--cli', '--helper', '--appid', '--automation-port', '--bootstrap']);
    for (const argument of process.argv.slice(2)) {
        const split = argument.indexOf('=');
        const key = argument.slice(0, split);
        if (split < 0 || !keys.has(key) || args[key]) throw new Error('Unknown or repeated argument: ' + argument);
        args[key] = argument.slice(split + 1);
    }
    for (const key of ['--module', '--output', '--cli', '--helper']) {
        if (!path.isAbsolute(args[key] || '')) throw new Error(key + ' must be an absolute path');
    }
    const port = Number(args['--automation-port'] || 49431);
    if (!Number.isInteger(port) || port < 1024 || port > 65535) throw new Error('Invalid automation port');
    const portProbe = net.createServer();
    await new Promise((resolve, reject) => { portProbe.once('error', reject); portProbe.listen(port, '127.0.0.1', resolve); });
    await new Promise(resolve => portProbe.close(resolve));
    const output = args['--output'];
    if (args['--bootstrap'] && args['--bootstrap'] !== 'true') throw new Error('Invalid bootstrap flag');
    const project = path.join(output, 'project');
    if (fs.existsSync(output)) throw new Error('Use a new owned output directory for this run');
    fs.mkdirSync(project, { recursive: true });
    fs.writeFileSync(path.join(output, 'owner.json'), JSON.stringify({ owner: 'NetGatewayTest', pid: process.pid }));
    const root = path.resolve(__dirname, '../../..');
    prepareSampleProject(project);
    if (args['--bootstrap']) {
        fs.writeFileSync(path.join(project, 'app.js'),
            "App({globalData:{netInterfaceReport:{state:'BOOTSTRAP_READY',scope:'automation-only'}}});");
    }
    fs.mkdirSync(path.join(project, 'net'));
    const factory = require(args['--module']);
    if (!factory.sdk || factory.sdk.bits !== 32) throw new Error('Official WeChat smoke requires the NetPeer Wasm32 SDK');
    const wasmName = factory.sdk.wasm;
    fs.copyFileSync(args['--module'], path.join(project, 'net/NetPeerAPI.js'));
    fs.writeFileSync(path.join(project, 'net', wasmName), require('./read_wasm').readWasm(args['--module']));
    const certRoot = path.join(root, 'src/NetGatewayTest/NetGatewayTest');
    const peers = new Set();
    const evidence = { startedUtc: new Date().toISOString(), state: 'RUNNING', tlsConnections: 0, receivedBytes: 0 };
    const server = tls.createServer({
        cert: fs.readFileSync(path.join(certRoot, 'NetTestTlsServer.crt')),
        key: fs.readFileSync(path.join(certRoot, 'NetTestTlsServer.key')),
        minVersion: 'TLSv1.2', maxVersion: 'TLSv1.2'
    }, socket => {
        peers.add(socket);
        ++evidence.tlsConnections;
        socket.on('close', () => peers.delete(socket));
        socket.on('error', () => {});
        attachApplicationEcho(socket, {
            mode: 'rpc',
            onHello: hello => { evidence.applicationHello = hello; },
            onRpc: () => { evidence.requests = (evidence.requests || 0) + 1; },
            onApplicationBytes: size => { evidence.receivedBytes += size; }
        });
    });
    server.on('tlsClientError', error => { evidence.peerTlsError = error.message; });
    const cancelled = new AbortController();
    const cancel = () => cancelled.abort();
    process.once('SIGINT', cancel);
    process.once('SIGTERM', cancel);
    let mini;
    let automationStarted = false;
    let automationFinished = false;
    const automationConnections = new Set();
    async function cli(argumentsList, name, timeoutMs, allowCancellation = true) {
        if (allowCancellation && cancelled.signal.aborted) throw new Error(name + ' cancelled');
        // Match the official cli.bat: the launcher resolves its package relative
        // to the bundled node.exe, not the test runner's arbitrary Node version.
        const executable = process.platform === 'win32' ? path.join(path.dirname(args['--cli']), 'node.exe') : process.execPath;
        if (!fs.existsSync(executable)) throw new Error('Missing official CLI runtime: ' + executable);
        const log = fs.openSync(path.join(output, name + '.log'), 'w');
        let child;
        try { child = spawn(executable, [args['--cli']].concat(argumentsList),
            { windowsHide: true, stdio: ['ignore', log, log] }); }
        finally { fs.closeSync(log); }
        await new Promise((resolve, reject) => {
            let failure, force, confirmation;
            const finish = error => {
                clearTimeout(timer);
                clearTimeout(force);
                clearTimeout(confirmation);
                cancelled.signal.removeEventListener('abort', abort);
                if (failure || error) reject(failure || error); else resolve();
            };
            const stop = reason => {
                if (failure) return;
                failure = new Error(name + reason);
                force = setTimeout(() => child.kill('SIGKILL'), 1000);
                confirmation = setTimeout(() => {
                    child.unref();
                    finish(new Error(name + ' exit not confirmed'));
                }, 3000);
                child.kill();
            };
            const abort = () => stop(' cancelled');
            const timer = setTimeout(() => stop(' timeout'), timeoutMs);
            child.once('error', finish);
            child.once('exit', code => finish(code === 0 ? null : new Error(name + ' exit ' + code)));
            if (allowCancellation) {
                cancelled.signal.addEventListener('abort', abort, { once: true });
                if (cancelled.signal.aborted) abort();
            }
        });
    }
    try {
        await new Promise((resolve, reject) => { server.once('error', reject); server.listen(0, '127.0.0.1', resolve); });
        fs.writeFileSync(path.join(project, 'test-config.js'), 'module.exports = ' + JSON.stringify({
            address: '127.0.0.1', port: server.address().port,
            authorityPem: fs.readFileSync(path.join(certRoot, 'NetTestTlsAuthority.crt'), 'ascii')
        }));
        fs.writeFileSync(path.join(project, 'project.config.json'), JSON.stringify({
            appid: args['--appid'] || 'touristappid', compileType: 'miniprogram', miniprogramRoot: './',
            projectname: 'NetGatewayTest', libVersion: '3.17.0',
            setting: { es6: true, enhance: true, urlCheck: false, minified: false }
        }, null, 2));
        const { connectBounded } = require(args['--helper']);
        automationStarted = true;
        await cli(['auto', '--project', project, '--auto-port', String(port), '--trust-project'], 'auto', 45000);
        const connectDeadline = performance.now() + 30000;
        let connectError;
        while (!mini && performance.now() < connectDeadline && !cancelled.signal.aborted) {
            try {
                const pending = Promise.resolve(connectBounded('ws://127.0.0.1:' + port,
                    Math.min(4000, connectDeadline - performance.now()), cancelled.signal, 30000)).then(value => {
                    // Retain ownership even if cancellation wins between resolution and awaiting it.
                    if (automationFinished) value.disconnect();
                    else automationConnections.add(value);
                    return value;
                });
                mini = await waitAutomation(pending, connectDeadline, cancelled.signal);
            } catch (error) {
                connectError = error;
                await waitAutomation(new Promise(resolve => setTimeout(resolve, 250)), connectDeadline, cancelled.signal);
            }
        }
        if (!mini) throw connectError || new Error('Automation connection cancelled');
        mini.on('exception', error => {
            evidence.exceptions = (evidence.exceptions || []).concat([error]);
        });
        evidence.tool = await waitAutomation(mini.send('Tool.getInfo'), performance.now() + 30000, cancelled.signal);
        const deadline = performance.now() + 30000;
        while (performance.now() < deadline && !cancelled.signal.aborted) {
            evidence.app = await waitAutomation(mini.evaluate(() => getApp().globalData.netInterfaceReport), deadline, cancelled.signal);
            if (evidence.app && evidence.app.state !== 'RUNNING') break;
            await waitAutomation(new Promise(resolve => setTimeout(resolve, 250)), deadline, cancelled.signal);
        }
        if (cancelled.signal.aborted || performance.now() >= deadline) throw new Error('Automation cancelled or deadline exceeded');
        if (!evidence.app || evidence.app.state === 'RUNNING') throw new Error('Actual mini-program did not finish before timeout');
        evidence.state = evidence.app.state;
        if (evidence.state === 'PASS' && (evidence.tlsConnections !== 1 || evidence.receivedBytes !== 65584 || evidence.requests !== 1)) {
            throw new Error('Independent TCP server evidence does not match mini-program result');
        }
        if (evidence.exceptions && evidence.exceptions.length) throw new Error('Uncaught mini-program exceptions');
    } catch (error) {
        evidence.state = 'FAIL';
        evidence.error = error.stack;
    } finally {
        automationFinished = true;
        for (const connection of automationConnections) {
            try { connection.disconnect(); }
            catch (error) { evidence.disconnectError = error.message; evidence.state = 'FAIL'; }
        }
        automationConnections.clear();
        try { if (automationStarted) await cli(['close', '--project', project], 'close', 15000, false); }
        catch (error) { evidence.closeError = error.message; evidence.state = 'FAIL'; }
        peers.forEach(socket => socket.destroy());
        await new Promise(resolve => server.close(resolve));
        if (cancelled.signal.aborted) { evidence.state = 'FAIL'; evidence.error = evidence.error || 'Automation cancelled'; }
        process.removeListener('SIGINT', cancel);
        process.removeListener('SIGTERM', cancel);
        fs.writeFileSync(path.join(output, 'report.json'), JSON.stringify(evidence, null, 2));
    }
    console.log(JSON.stringify(evidence, null, 2));
    process.exitCode = evidence.state === 'PASS' ||
        (args['--bootstrap'] && evidence.state === 'BOOTSTRAP_READY') ? 0 : 1;
}

module.exports = { prepareSampleProject };
if (require.main === module) { process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack); process.exitCode = 2; }); }