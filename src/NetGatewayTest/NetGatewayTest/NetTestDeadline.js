'use strict';

// 每个异步步骤共享同一截止时间；过期后拒绝所有后续步骤，不留下仍会启动子进程的旧任务。
const assert = require('node:assert/strict');
const { performance } = require('node:perf_hooks');

// 观察迟到拒绝时不捕获wait调用上下文，源Promise可以比期限对象活得更久。
function ignoreRejection() {}

// 完成即解除双向借用；底层操作迟到时只能看到已经清空的等待记录。
function settleWait(waiter, failed, value) {
    if (!waiter.owner) return;
    waiter.owner.waiters.delete(waiter);
    const complete = failed ? waiter.reject : waiter.resolve;
    waiter.owner = waiter.resolve = waiter.reject = null;
    complete(value);
}

class NetTestDeadline {
    constructor(milliseconds, label) {
        assert.ok(Number.isSafeInteger(milliseconds) && milliseconds > 0 && milliseconds <= 2147483647);
        this.label = String(label || 'Test');
        this.end = performance.now() + milliseconds;
        this.closed = false;
        this.failure = null;
        this.waiters = new Set();
        this.deadline = new Promise((resolve, reject) => { this.reject = reject; });
        // 同步异常也会进入close，拒绝通知必须始终有人观察。
        this.deadline.catch(() => {});
        this.timer = setTimeout(() => this.expire(), milliseconds);
    }

    expire() {
        if (this.closed) return;
        this.failure = new Error(this.label + ' deadline exceeded');
        this.close();
    }

    check() {
        if (!this.closed && performance.now() >= this.end) this.expire();
        if (this.closed) throw this.failure || new Error(this.label + ' already closed');
    }

    async wait(pending) {
        // 即使调用前已过期，也要观察传入Promise的拒绝，避免未处理的异步异常。
        const observed = Promise.resolve(pending);
        observed.catch(ignoreRejection);
        this.check();
        // 不将每次等待挂到长期存活的deadline Promise；否则已完成的大结果也会被它保留。
        const value = await new Promise((resolve, reject) => {
            const waiter = { owner: this, resolve, reject };
            this.waiters.add(waiter);
            // 只绑定记录，不让迟到回调的词法上下文继续借用本次wait的this和返回Promise。
            observed.then(settleWait.bind(null, waiter, false), settleWait.bind(null, waiter, true));
        });
        this.check();
        return value;
    }

    // Close all owned resources even when an earlier release fails. Preserve the caller's business error.
    static async finish(deadline, clients, children, failure) {
        const errors = [];
        const attempt = action => { try { action(); } catch (error) { errors.push(error); } };
        if (deadline) attempt(() => deadline.close());
        for (const client of clients) if (client) attempt(() => client.dispose());
        for (const child of children) attempt(() => child.cancel());
        await Promise.all(children.map(child => child.completed.catch(error => { errors.push(error); })));
        if (errors.length) {
            const detail = errors.map(error => error.stack || String(error)).join('\n');
            if (!failure) throw new AggregateError(errors, 'Owned resource cleanup failed:\n' + detail);
            failure.cleanupErrors = errors;
            failure.stack = (failure.stack || String(failure)) + '\nCleanup failures:\n' + detail;
        }
        if (failure) throw failure;
    }

    close() {
        if (this.closed) return;
        this.closed = true;
        clearTimeout(this.timer);
        const error = this.failure || new Error(this.label + ' closed');
        this.reject(error);
        for (const waiter of this.waiters) settleWait(waiter, true, error);
    }
}

module.exports = NetTestDeadline;