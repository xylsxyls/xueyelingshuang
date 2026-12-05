'use strict';
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
function check(value, message) { if (!value) throw new Error(message); }

// Cancellation affects only children created by this host; never enumerate global processes.
const ownedChildren = new Set();
let cancelling = false;
let signalsInstalled = false;
function cancelOwned() {
    cancelling = true;
    process.exitCode = 1;
    for (const entry of ownedChildren) entry.cancel();
}
function installSignals() {
    if (signalsInstalled) return;
    signalsInstalled = true;
    process.on('SIGINT', cancelOwned);
    process.on('SIGTERM', cancelOwned);
    // The private Node IPC channel lets an owning test stop a nested host before forcing exit.
    process.on('message', message => { if (message && message.netGatewayTestCancel === true) cancelOwned(); });
    if (process.channel && typeof process.channel.unref === 'function') process.channel.unref();
}

// Node closes unlisted descriptors during spawn. Preserve only verified ancestor
// lifetime pipes, at the same descriptor numbers, through this test host.
function inheritedLifetime() {
    const name = 'NET_GATEWAY_TEST_LIFETIME_FDS';
    const value = process.env[name] || '';
    const stdio = ['ignore', 'pipe', 'pipe'];
    if (process.platform !== 'win32' && value) {
        const entries = value.split(',');
        check(entries.length <= 64, 'Too many test supervisor ancestors');
        const seen = new Set();
        for (const entry of entries) {
            const match = /^([0-9]+):([0-9]+):([0-9]+)$/.exec(entry);
            check(match, 'Invalid test supervisor descriptor');
            const descriptor = Number(match[1]);
            check(Number.isInteger(descriptor) && descriptor >= 3 && descriptor <= 4095 &&
                !seen.has(descriptor), 'Invalid or duplicate test supervisor descriptor');
            const identity = fs.fstatSync(descriptor, { bigint: true });
            check(identity.isFIFO() && identity.dev === BigInt(match[2]) && identity.ino === BigInt(match[3]),
                'Test supervisor descriptor identity changed');
            seen.add(descriptor);
            while (stdio.length <= descriptor) stdio.push('ignore');
            stdio[descriptor] = descriptor;
        }
    }
    return { name, value, stdio };
}

// Observe only the child this call creates; the gateway launcher validates its fixtures separately.
function start(executable, args, name, output, readiness, environment) {
    check(!cancelling, 'Test process host was cancelled');
    installSignals();
    check(path.basename(name) === name && name !== '.' && name !== '..', 'Invalid owned log name');
    const lifetime = inheritedLifetime();
    const logPath = path.join(output, name + '.json');
    // 在启动前占用新日志路径，拒绝复用旧证据；失败时尚无子进程需要清理。
    fs.closeSync(fs.openSync(logPath, 'wx'));
    let stdout = '';
    let stderr = '';
    let closed = false;
    let failure = null;
    let readyResolve;
    let readyReject;
    const observers = new Set();
    const observedRecords = new Set();
    const ready = new Promise((resolve, reject) => { readyResolve = resolve; readyReject = reject; });
    ready.catch(() => {});
    const env = environment ? Object.assign({}, process.env, environment) : Object.assign({}, process.env);
    if (lifetime.value) env[lifetime.name] = lifetime.value;
    else delete env[lifetime.name];
    const nodeChild = path.resolve(executable).toLowerCase() === path.resolve(process.execPath).toLowerCase();
    if (nodeChild) lifetime.stdio.push('ipc');
    const child = spawn(executable, args, { windowsHide: true, stdio: lifetime.stdio, env });
    let forcedStop;
    let confirmStop;
    let rejectCompletion;
    const owned = { cancel() {
        if (closed || confirmStop) return;
        readyReject(new Error('Owned process cancelled: ' + name));
        const grace = nodeChild ? 5000 : 2000;
        forcedStop = setTimeout(() => {
            if (child.exitCode === null && child.signalCode === null) child.kill('SIGKILL');
        }, grace);
        // 即使直接子进程已退出，继承输出管道的后代也可能令 close 一直等不到。
        confirmStop = setTimeout(() => {
            failure = failure || new Error(name + ' child close was not confirmed after cancellation');
            process.exitCode = 1;
            rejectCompletion(failure);
            child.stdout.destroy();
            child.stderr.destroy();
            if (child.connected) child.disconnect();
            child.unref();
            notify();
        }, grace + 2000);
        if (child.exitCode !== null || child.signalCode !== null) return;
        if (nodeChild && child.connected) child.send({ netGatewayTestCancel: true }, error => {
            if (error && child.exitCode === null && child.signalCode === null) child.kill();
        });
        else child.kill();
    } };
    ownedChildren.add(owned);
    child.once('close', () => {
        clearTimeout(forcedStop);
        clearTimeout(confirmStop);
        ownedChildren.delete(owned);
    });
    // setEncoding使用增量解码器，UTF8字符跨两次pipe回调仍保持原字节含义。
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    const notify = () => { for (const observer of Array.from(observers)) observer(); };
    child.stdout.on('data', text => {
        if (failure) return;
        stdout += text;
        if (stdout.length + stderr.length > 64 * 1024 * 1024) {
            failure = new Error(name + ' output exceeded 64 MiB test budget');
            owned.cancel();
        }
        // 就绪判断只接受完整行，防止半个PID被当成真正的进程身份。
        const end = stdout.lastIndexOf('\n');
        readiness.lastIndex = 0;
        const match = readiness.exec(stdout.slice(0, end + 1));
        if (!failure && match) readyResolve(match);
        notify();
    });
    child.stderr.on('data', text => {
        if (failure) return;
        stderr += text;
        if (stdout.length + stderr.length > 64 * 1024 * 1024) {
            failure = new Error(name + ' output exceeded 64 MiB test budget');
            owned.cancel();
        }
        notify();
    });
    const completed = new Promise((resolve, reject) => {
        rejectCompletion = reject;
        child.once('error', error => { failure = error; readyReject(error); notify(); });
        child.once('close', (code, signal) => {
            closed = true;
            readyReject(failure || new Error(name + ' exited before readiness'));
            try {
                fs.writeFileSync(logPath, JSON.stringify({ code, signal, stdout, stderr }, null, 2));
            } catch (error) { failure = failure || error; }
            notify();
            if (!failure && observedRecords.size) {
                const lines = stdout.slice(0, stdout.lastIndexOf('\n') + 1).split('\n');
                for (const prefix of observedRecords) {
                    if (lines.filter(line => line.startsWith(prefix + ' ')).length !== 1) {
                        failure = new Error('Duplicate ' + prefix + ' statistics');
                        break;
                    }
                }
            }
            if (failure) reject(failure);
            else resolve({ code, signal, stdout, stderr });
        });
    });
    // 观察可能稍晚才被调用，进程先失败仍要保存原错误，不能变成未处理拒绝。
    completed.catch(() => {});
    const record = prefix => {
        check(/^[A-Z][A-Z0-9_]*$/.test(prefix), 'Invalid statistics record prefix');
        const pending = new Promise((resolve, reject) => {
            const inspect = () => {
                try {
                    if (failure) throw failure;
                    const lines = stdout.slice(0, stdout.lastIndexOf('\n') + 1).split('\n');
                    const records = lines.filter(line => line.startsWith(prefix + ' '));
                    if (records.length > 1) throw new Error('Duplicate ' + prefix + ' statistics');
                    if (records.length === 1) {
                        const value = JSON.parse(records[0].slice(prefix.length + 1));
                        observers.delete(inspect);
                        observedRecords.add(prefix);
                        resolve(value);
                    } else if (closed) throw new Error(prefix + ' missing: ' + stderr);
                } catch (error) {
                    observers.delete(inspect);
                    reject(error);
                }
            };
            observers.add(inspect);
            inspect();
        });
        pending.catch(() => {});
        return pending;
    };
    return { child, ready, completed, record, cancel: owned.cancel };

}

module.exports = { start };

// A standalone reverse check also runs under NetTestProcess on POSIX. Two real
// Node spawn generations must preserve every ancestor FD despite an env override.
async function selfcheck(output) {
    check(path.isAbsolute(output), 'Selfcheck output must be absolute');
    fs.mkdirSync(output);
    const entry = path.resolve(__filename);
    const leaf = "process.stdout.write('PIPE_FORWARD_READY\\n')";
    const middle = `const host = require(${JSON.stringify(entry)});` +
        `const run = host.start(process.execPath, ['-e', ${JSON.stringify(leaf)}], 'leaf',` +
        `${JSON.stringify(output)}, /^PIPE_FORWARD_READY$/m, { NET_GATEWAY_TEST_LIFETIME_FDS: 'invalid' });` +
        "run.completed.then(result => { if (result.code !== 0 || result.signal || result.stdout !== 'PIPE_FORWARD_READY\\n') process.exitCode = 1; else process.stdout.write('PIPE_FORWARD_READY\\n'); }).catch(error => { console.error(error); process.exitCode = 1; });";
    const run = start(process.execPath, ['-e', middle], 'middle', output, /^PIPE_FORWARD_READY$/m,
        { NET_GATEWAY_TEST_LIFETIME_FDS: 'invalid' });
    const result = await run.completed;
    check(result.code === 0 && !result.signal && result.stdout === 'PIPE_FORWARD_READY\n', 'Recursive Node FD forwarding failed');
    const variable = 'NET_GATEWAY_TEST_LIFETIME_FDS';
    const original = process.env[variable];
    if (process.platform !== 'win32') {
        let rejected = false;
        try {
            process.env[variable] = '1:0:0';
            start(process.execPath, ['-e', leaf], 'invalid', output, /^PIPE_FORWARD_READY$/m);
        } catch (error) { rejected = true; }
        finally {
            if (original === undefined) delete process.env[variable];
            else process.env[variable] = original;
        }
        check(rejected && !fs.existsSync(path.join(output, 'invalid.json')), 'Invalid ancestry was not rejected before spawn');
    }
    process.stdout.write('PROCESS_HOST_SELFCHECK_PASS ancestry=' + (original ? original.split(',').length : 0) + '\n');
}

if (require.main === module) {
    if (process.argv.length !== 4 || process.argv[2] !== '--selfcheck') {
        process.exitCode = 2;
    } else {
        process.exitCode = 125;
        selfcheck(process.argv[3]).then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 1; });
    }
}