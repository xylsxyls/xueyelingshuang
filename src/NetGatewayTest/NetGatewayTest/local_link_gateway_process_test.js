'use strict';
const Deadline = require('./NetTestDeadline');

// Actual desktop path: endpoint -> ProcessWork -> client gateway -> TCP -> server gateway.
const fs = require('fs');
const path = require('path');
const { start: observe } = require('./NetTestProcessHost');
const fixture = require('./NetGatewayFixture');

function check(value, message) { if (!value) throw new Error(message); }

function start(executable, args, name, output, readiness, environment) {
    fixture.scope(output);
    // 受控业务探针属于测试程序，正式网关只运行网关功能。
    if (args.some(value => value.startsWith('--self-test-'))) {
        executable = path.join(path.dirname(executable),
            path.extname(executable).toLowerCase() === '.exe' ? 'NetGatewayTest1.0.exe' : 'NetGatewayTest1.0');
    }
    // 桌面客户端始终由C++夹具启动真实Guard；JS不伪造许可或使用原Manager直启入口。
    else if (/^(?:NetClientManager(?:1\.1)?|NetGatewayTestClient)(?:\.exe)?$/i.test(path.basename(executable)) ||
        (/^NetGatewayTest1\.0(?:\.exe)?$/i.test(path.basename(executable)) &&
        args.some(value => value.startsWith('--address=')))) {
        executable = path.join(path.dirname(executable),
            process.platform === 'win32' ? 'NetGatewayTest1.0.exe' : 'NetGatewayTest1.0');
        args = ['--client-stack-host'].concat(args);
    }
    else if (/^NetGatewayTest1\.0(?:\.exe)?$/i.test(path.basename(executable)) &&
        args.some(value => value.startsWith('--listen='))) {
        args = ['--node-host'].concat(args);
    }
    fixture.verify(executable, environment);
    if (args.some(value => value.startsWith('--listen=')) && !args.some(value => value.startsWith('--seeds='))) {
        args = args.concat(['--advertise=127.0.0.1', '--seeds=127.0.0.1:1']);
    }
    if (args.some(value => value.startsWith('--address=')) && !args.some(value => value.startsWith('--seeds='))) {
        const port = args.find(value => value.startsWith('--port='));
        if (port) args = args.concat(['--seeds=127.0.0.1:' + port.slice(7)]);
    }
    return observe(executable, args, name, output, readiness, environment);
}
async function main() {
    const options = {};
    for (const argument of process.argv.slice(2)) {
        const split = argument.indexOf('=');
        check(split > 0, 'Expected --name=value');
        options[argument.slice(0, split)] = argument.slice(split + 1);
    }
    for (const key of ['--server', '--client', '--test', '--output']) check(options[key], 'Missing ' + key);
    const output = path.resolve(options['--output']);
    check(!fs.existsSync(output), 'Output must be a fresh owned directory');
    fs.mkdirSync(output, { recursive: true });
    let report;
    let failure;
    const children = [];
    let deadline;
    try {
        // 不支持的参数必须在启动前拒绝；只清理本测试实际创建的进程。
        let invalidArgumentsRejected = 0;
        for (const [executable, variants, role] of [
            [options['--client'], [['--legacy=127.0.0.1'], ['--legacy'], ['--replace', '--legacy=127.0.0.1']], 'client'],
            [options['--server'], [['--legacy'], ['--legacy=127.0.0.1'], ['--protocol=3', '--legacy']], 'server']
        ]) {
            for (let index = 0; index < variants.length; ++index) {
                const entry = start(path.resolve(executable), variants[index], 'invalid-' + role + '-' + index,
                    output, /RETIRED_MODE_MUST_NOT_START/);
                children.push(entry);
                let deadline;
                try {
                    const stopped = await Promise.race([entry.completed, new Promise((resolve, reject) => {
                        deadline = setTimeout(() => reject(new Error('Invalid ' + role + ' mode was not rejected')), 3000);
                    })]);
                    check(stopped.code === 2 && !stopped.signal &&
                        !/GATEWAY_READY|CLIENT_STACK_STARTED|CLIENT_STACK_STATE|CLIENT_GATEWAY_BOUND/.test(stopped.stdout),
                        'Invalid ' + role + ' argument was accepted');
                    ++invalidArgumentsRejected;
                } finally {
                    clearTimeout(deadline);
                }
            }
        }
        deadline = new Deadline(18000, "local_link_gateway test");
        // 所有启动均属于本轮；超时或取消后不得在清理快照之外新增子进程。
        const ownedStart = (...parameters) => { deadline.check(); return start(...parameters); };
        const serverStop = path.join(output, 'server.stop');
        const clientStop = path.join(output, 'client.stop');
        const server = ownedStart(path.resolve(options['--server']), ['--protocol=3', '--listen=127.0.0.1', '--port=0',
            '--identity-directory=' + path.join(output, 'identity'), '--stop-file=' + serverStop, '--run-for-ms=20000'],
            'server', output, /GATEWAY_READY port=(\d+) pid=(\d+)/);
        children.push(server);
        await (async () => {
            const serverReady = await deadline.wait(server.ready);
            const client = ownedStart(path.resolve(options['--client']), ['--protocol=3', '--address=127.0.0.1', '--port=' + serverReady[1],
                '--cache-file=' + path.join(output, 'client-nodes.cache'),
                '--stop-file=' + clientStop, '--run-for-ms=18000'], 'client', output, /CLIENT_STACK_STARTED pid=(\d+)/);
            children.push(client);
            const clientReady = await deadline.wait(client.ready);
            const test = ownedStart(path.resolve(options['--test']), ['--managed-local-test=' + clientReady[1]], 'endpoint', output,
                /MANAGED_LOCAL_GATEWAY_PASS/);
            children.push(test);
            const tested = await deadline.wait(test.completed);
            check(tested.code === 0 && /MANAGED_LOCAL_GATEWAY_PASS/.test(tested.stdout), 'Desktop endpoint test failed');
            const grantAudit = ownedStart(path.resolve(options['--test']), ['--service-grant-test=' + serverReady[2]],
                'service-grant-audit', output, /Service grant actual IPC positions=8 rejected=\d+ PASS/);
            children.push(grantAudit);
            const granted = await deadline.wait(grantAudit.completed);
            check(granted.code === 0 && /positions=8 rejected=\d+ PASS/.test(granted.stdout), 'Service grant copy audit failed');
            fs.writeFileSync(clientStop, '');
            fs.writeFileSync(serverStop, '');
            const stopped = await deadline.wait(Promise.all([client.completed, server.completed]));
            check(stopped.every(value => value.code === 0 && !value.signal), 'Owned gateways did not stop normally');
            // 仅借用本次测试节点的隔离叶子身份；正式程序和发布包不携带测试密钥。
            for (const [mode, name, marker] of [
                ['--link-auth-audit', 'link-auth-audit', /Link auth checks=\d+ PASS/],
                ['--link-output-audit', 'link-output-audit', /Link output queue checks=\d+ PASS/],
                ['--link-input-audit', 'link-input-audit', /Link input drain checks=\d+ PASS/],
                ['--sender-link-audit', 'sender-link-audit', /Sender link drain checks=\d+ PASS/]
            ]) {
                const audit = ownedStart(path.resolve(options['--test']), [mode, path.join(output, 'identity', 'identity.dat')],
                    name, output, marker);
                children.push(audit);
                const result = await deadline.wait(audit.completed);
                check(result.code === 0 && !result.signal && marker.test(result.stdout), name + ' failed');
            }
        })();
        report = JSON.stringify({ pass: true,
            path: ['endpoint', 'ProcessWork', 'NetClientManager', 'TCP', 'NetServerManager'],
            requestId: '8123456789abcdef', unregisteredServiceRejected: true, invalidArgumentsRejected, serviceGrantCopyAudited: true, linkInputDrainAudited: true, senderLinkDrainAudited: true, linkOutputQueueAudited: true, linkAuthenticationAudited: true }, null, 2);

    } catch (error) {
        failure = error;
    }
    try {
        await Deadline.finish(deadline, [], children, failure);
    } catch (error) {
        fs.writeFileSync(path.join(output, 'failure.json'), JSON.stringify({ error: String(error.stack || error) }, null, 2));
        throw error;
    }
    fs.writeFileSync(path.join(output, 'result.json'), report);
    console.log('Actual ProcessWork -> transparent client gateway -> actual server gateway: PASS');
}

if (require.main === module) { process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || String(error)); process.exitCode = 1; }); }
module.exports = { start };