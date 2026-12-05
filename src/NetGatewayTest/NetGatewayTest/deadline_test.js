'use strict';

const assert = require('node:assert/strict');
const Deadline = require('./NetTestDeadline');
const turn = () => new Promise(resolve => setImmediate(resolve));

// GC 专用入口可选择原始模块，复用同一独立预期验证旧版失败；不启动子进程或网络。
async function gcRegression(Subject = Deadline) {
    if (typeof global.gc !== 'function') {
        console.log('DEADLINE_GC NOT_RUN: launch Node with --expose-gc');
        return false;
    }
    const collect = async (references, label) => {
        let retained = references.length;
        // WeakRef.deref 在本 job 内保活；每次 GC 必须先跨 task turn。
        for (let attempt = 0; attempt < 20; ++attempt) {
            await turn();
            global.gc();
            retained = references.filter(reference => reference.deref() !== undefined).length;
            if (retained === 0) return;
        }
        assert.equal(retained, 0, label + ': retained ' + retained + '/' + references.length);
    };
    const returnedValue = async (deadline, failed) => {
        const bytes = new Uint8Array(1048576);
        const reference = new WeakRef(bytes);
        if (failed) {
            const error = Object.assign(new Error('owned rejection payload'), { code: 'GC_PAYLOAD', bytes });
            await assert.rejects(deadline.wait(Promise.reject(error)), actual => actual === error);
        } else {
            assert.equal(await deadline.wait(Promise.resolve(bytes)), bytes);
        }
        return reference;
    };
    const deadline = new Subject(30000, 'GC return lifetime');
    try {
        const values = [];
        for (let index = 0; index < 40; ++index) values.push(await returnedValue(deadline, false));
        await collect(values, 'Completed return values must be collectible while deadline stays open');
        deadline.check();
        const failures = [];
        for (let index = 0; index < 8; ++index) failures.push(await returnedValue(deadline, true));
        await collect(failures, 'Completed rejection payloads must be collectible while deadline stays open');
        deadline.check();
    } finally { deadline.close(); }
    let release;
    const underlying = new Promise(resolve => { release = resolve; });
    const cancelledOwner = async () => {
        const owner = new Subject(30000, 'GC cancelled owner');
        owner.borrowed = new Uint8Array(1048576);
        const reference = new WeakRef(owner.borrowed);
        const pending = owner.wait(underlying);
        owner.close();
        await assert.rejects(pending, /closed/);
        return reference;
    };
    try {
        await collect([await cancelledOwner()], 'An unfinished underlying operation must not retain its cancelled owner');
    } finally { release(); await turn(); }
    console.log('DEADLINE_GC checks=3 resolvedMiB=40 rejectedMiB=8 cancelledMiB=1 PASS');
    return true;
}

async function main() {
    let gcOnly = false;
    let subject = Deadline;
    let moduleSpecified = false;
    for (const argument of process.argv.slice(2)) {
        if (argument === '--gc-only' && !gcOnly) gcOnly = true;
        else if (argument.startsWith('--deadline-module=') && !moduleSpecified) {
            const modulePath = argument.slice('--deadline-module='.length);
            assert.notEqual(modulePath, '', '--deadline-module requires a nonempty path');
            moduleSpecified = true;
            subject = require(require('node:path').resolve(modulePath));
        } else throw new Error('Unknown or duplicate deadline test argument: ' + argument);
    }
    assert.ok(!moduleSpecified || gcOnly, '--deadline-module requires --gc-only');
    if (gcOnly) {
        if (!await gcRegression(subject)) process.exitCode = 2;
        return;
    }
    let checked = 0;
    for (const value of [0, -1, 0.5, NaN, Infinity, 2147483648]) {
        assert.throws(() => new Deadline(value)); ++checked;
    }
    const ordinary = new Deadline(5000);
    try {
        assert.equal(await ordinary.wait(Promise.resolve(123)), 123); ++checked;
        await assert.rejects(ordinary.wait(Promise.reject(new Error('underlying failure'))), /underlying failure/); ++checked;
    } finally { ordinary.close(); }
    await assert.rejects(ordinary.wait(Promise.resolve(1)), /closed/); ++checked;
    await assert.rejects(ordinary.wait(Promise.reject(new Error('after close'))), /closed/); ++checked;
    const expired = new Deadline(20, 'bounded');
    let release;
    let executedAfterWait = false;
    const operation = (async () => {
        await expired.wait(new Promise(resolve => { release = resolve; }));
        executedAfterWait = true;
    })();
    await assert.rejects(operation, /bounded deadline exceeded/); ++checked;
    release();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(executedAfterWait, false); ++checked;
    await assert.rejects(expired.wait(Promise.resolve()), /deadline exceeded/); ++checked;
    const cancelled = new Deadline(5000);
    const pending = cancelled.wait(new Promise(() => {}));
    cancelled.close();
    await assert.rejects(pending, /closed/); ++checked;
    cancelled.close();
    assert.equal(cancelled.closed, true); ++checked;
    const original = Object.assign(new Error('original error identity'), { code: 'ORIGINAL_CODE' });
    const errors = new Deadline(5000);
    try {
        await assert.rejects(errors.wait(Promise.reject(original)), actual => actual === original && actual.code === 'ORIGINAL_CODE'); ++checked;
        let rejectLate;
        const first = errors.wait(new Promise(() => {}));
        const second = errors.wait(new Promise((_resolve, reject) => { rejectLate = reject; }));
        errors.failure = original;
        errors.close();
        await assert.rejects(first, actual => actual === original); ++checked;
        await assert.rejects(second, actual => actual === original); ++checked;
        rejectLate(new Error('late rejection must stay observed'));
        await turn();
        await assert.rejects(errors.wait(Promise.resolve(1)), actual => actual === original); ++checked;
    } finally { errors.close(); }
    const boundary = new Deadline(5000, 'completion boundary');
    try {
        let complete;
        const pending = boundary.wait(new Promise(resolve => { complete = resolve; }));
        complete(123);
        queueMicrotask(() => boundary.expire());
        await assert.rejects(pending, /completion boundary deadline exceeded/); ++checked;
    } finally { boundary.close(); }
    const { finishFileRetry } = require('./tls_interop_test');
    const completeFlow = { done: () => true, wait: () => Promise.resolve(0) };
    for (const instant of [99, 100, 101]) {
        const pending = finishFileRetry(completeFlow, completeFlow, 100, () => instant);
        if (instant < 100) await pending;
        else await assert.rejects(pending, /completion deadline/);
        ++checked;
    }
    let clock = 99;
    const lateFlow = { done: () => true, wait: async () => { clock = 100; return 0; } };
    await assert.rejects(finishFileRetry(completeFlow, lateFlow, 100, () => clock), /results completed after deadline/); ++checked;
    const { verifyOwnedExit, plaintextRejected } = require('./gateway_process_test');
    verifyOwnedExit({ code: 0, signal: null }, true); ++checked;
    for (const [result, requested] of [
        [{ code: 0, signal: null }, false], [{ code: 7, signal: null }, true],
        [{ code: null, signal: 'SIGTERM' }, true]]) {
        assert.throws(() => verifyOwnedExit(result, requested)); ++checked;
    }
    // A real unbound loopback port must fail the rejection oracle rather than impersonate TLS rejection.
    const server = require('node:net').createServer();
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
    const unusedPort = server.address().port;
    await new Promise(resolve => server.close(resolve));
    const refusal = new Deadline(3000, 'refused plaintext');
    try {
        await assert.rejects(plaintextRejected(unusedPort, pending => refusal.wait(pending), []),
            error => error.code === 'ECONNREFUSED'); ++checked;
    } finally { refusal.close(); }
    const gcRan = await gcRegression();
    await require('./suite_deadline_test').run();
    await require('./signal_cancellation_test').run();
    console.log('NET_TEST_REPORT ' + JSON.stringify({ suite: 'deadline-assertions', complete: true, checks: checked,
        rows: [{ id: 1, state: 'PASS' }, { id: 2, state: gcRan ? 'PASS' : 'NOT_RUN' },
            { id: 3, state: 'PASS' }, { id: 4, state: 'PASS' }] }));
}

process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 1; });