'use strict';
// Basic portable host-bridge evidence in Node WebAssembly. This is not a
// WXWebAssembly, TCPSocket, WeChat filesystem or device qualification result.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const fsp = require('node:fs/promises');
const path = require('node:path');
const crypto = require('node:crypto');
const { performance } = require('node:perf_hooks');
const { setModuleBits } = require('./WasmMemory');

// Exercise the generated JS facade and actual C++ state machine with a paused
// monotonic clock. Long idle timers deliberately cannot enforce these boundaries.
async function fileDeadlineScenario(module, directory, phase, elapsed) {
    let now = 1000, release, enter, closes = 0, commits = 0, writes = 0, flushes = 0;
    const entered = new Promise(resolve => { enter = resolve; });
    const gate = () => new Promise(resolve => { release = resolve; enter(); });
    const pendingWrite = phase === 'write-start' || phase === 'cancel-write-start';
    const oneByte = phase === 'read' || phase === 'data' || pendingWrite;
    const content = phase === 'write' ? Buffer.from([0x46, 0x47]) : oneByte ? Buffer.from([0x46]) : Buffer.alloc(0);
    const metadata = Buffer.alloc(160);
    metadata.write('NFI2');
    for (const [offset, value] of [[4, 2], [8, 2], [12, 2], [16, 1024], [20, 2]]) metadata.writeUInt32BE(value, offset);
    metadata.writeBigUInt64BE(BigInt(content.length), 24);
    metadata.writeBigUInt64BE(77n, 40);
    metadata.writeBigUInt64BE(BigInt(Math.floor(Date.now() / 1000) + 60), 48);
    crypto.randomBytes(16).copy(metadata, 56);
    crypto.randomBytes(32).copy(metadata, 72);
    crypto.createHash('sha256').update(content).digest().copy(metadata, 104);
    const part = path.join(directory, 'deadline-' + phase + '-' + elapsed + '.part');
    const final = part + '.complete';
    await fsp.writeFile(part, content, { flag: 'wx' });
    const sent = [], returned = [];
    const client = (output, controlled) => ({
        runtime: { module }, ready: true, disposed: false,
        options: { clock: () => controlled ? now : 1000 }, schedulePump() {},
        sendFrame(fields, payload) { output.push({ kind: fields[0], product: fields[1],
            requestLow: fields[2], requestHigh: fields[3], type: fields[4], payload: payload.slice() }); },
        fail(error) { throw error; }
    });
    const options = { pollIntervalMs: 2000, progressTimeoutMs: 1000 };
    let sender, receiver;
    const settle = () => new Promise(resolve => setImmediate(resolve));
    try {
        sender = new module.NetFileTransfer(client(sent, phase === 'read' || phase === 'ack'), metadata, 4, true, {
            ...options, async read() { if (phase === 'read') await gate(); return new Uint8Array(content); },
            async close() { if (phase === 'read') ++closes; }
        });
        if (phase !== 'read') receiver = new module.NetFileTransfer(client(returned, phase !== 'ack'), metadata, 4, false, {
            ...options, maxWriteBytes: 1, async read() { throw new Error('No prefix expected'); },
            async write() { ++writes; if (phase === 'write' && writes === 1) await gate(); },
            async flush() { ++flushes; if (phase === 'flush') await gate(); },
            async close() { ++closes; if (phase === 'close') await gate(); },
            async commit() { ++commits; if (phase === 'commit') await gate(); await fsp.rename(part, final); }
        });
        sender.poll();
        const timely = elapsed < 1000;
        if (phase === 'read') {
            await entered;
            now += elapsed; release();
            await settle();
            assert.equal(sent.filter(frame => frame.kind === 9).length, timely ? 1 : 0, 'late read must not emit DATA');
            assert.equal(sender.closed, !timely);
            if (!timely) assert.equal(await sender.wait(), -9);
        } else {
            await settle();
            const data = sent.find(frame => frame.kind === 9);
            assert.ok(data, 'real C++ flow emits DATA/END');
            if (phase === 'data') now += elapsed;
            const retained = [];
            const heap = module.HEAPU8;
            const ownSlice = Object.getOwnPropertyDescriptor(heap, 'slice');
            const originalSlice = heap.slice;
            if (pendingWrite) heap.slice = function(begin, end) {
                const copy = originalSlice.call(this, begin, end);
                if (copy.length === 1 && copy[0] === 0x46) retained.push(copy);
                return copy;
            };
            try { assert.equal(receiver.accept(data), true); }
            finally {
                if (pendingWrite) {
                    if (ownSlice) Object.defineProperty(heap, 'slice', ownSlice);
                    else delete heap.slice;
                }
            }
            if (pendingWrite) {
                assert.equal(retained.length, 1, 'observe the actual prepared write copy');
                if (phase === 'cancel-write-start') receiver.cancel(-10);
                else now += elapsed;
                await settle();
                const rejected = phase === 'cancel-write-start' || !timely;
                assert.equal(writes, rejected ? 0 : 1, 'cancelled or expired queued write must not start I/O');
                assert.ok(retained[0].every(byte => byte === 0), 'prepared copy must be wiped even if work never started');
                if (rejected) assert.equal(await receiver.wait(), phase === 'cancel-write-start' ? -10 : -9);
            } else if (phase === 'data') {
                await settle();
                assert.equal(writes, timely ? 1 : 0, 'late DATA must not start durable writes');
                assert.equal(receiver.closed, !timely);
                if (!timely) assert.equal(await receiver.wait(), -9);
            } else if (phase === 'write') {
                await entered;
                now += elapsed; release();
                await settle();
                assert.equal(writes, timely ? 2 : 1, 'expired write completion must not start another chunk');
                assert.equal(flushes, timely ? 1 : 0, 'expired write completion must not start flush');
                assert.equal(receiver.closed, !timely);
                if (!timely) assert.equal(await receiver.wait(), -9);
            } else if (phase === 'ack') {
                assert.equal(await receiver.wait(), 0);
                const ack = returned.find(frame => frame.kind === 10 && Buffer.from(frame.payload).readUInt32BE(4) === 1);
                assert.ok(ack, 'real receiver produces committed ACK');
                now += elapsed;
                assert.equal(sender.accept(ack), true);
                assert.equal(await sender.wait(), timely ? 0 : -9, 'late final ACK must not report success');
            } else {
                await entered;
                now += elapsed; release();
                assert.equal(await receiver.wait(), timely ? 0 : -9, 'late host completion must not report success');
                assert.equal(closes, 1, 'file close occurs exactly once');
                assert.equal(commits, phase === 'commit' || timely ? 1 : 0, 'no new publication after expiry');
                assert.equal(fs.existsSync(final), phase === 'commit' || timely, 'retain already published file on late commit completion');
            }
        }
    } finally {
        if (release) release();
        for (const flow of [sender, receiver]) if (flow) flow.cancel();
        await Promise.all([sender, receiver].filter(Boolean).map(flow => flow.wait()));
    }
}

async function main() {
    const args = Object.fromEntries(process.argv.slice(2).map(value => {
        const split = value.indexOf('=');
        if (split < 0) throw new Error('Expected key=value');
        return [value.slice(0, split), value.slice(split + 1)];
    }));
    if (!path.isAbsolute(args['--module'] || '') || !path.isAbsolute(args['--report'] || '')) throw new Error('Absolute module/report required');
    const directory = path.join(path.dirname(args['--report']), 'wasm-file-owned-' + crypto.randomBytes(8).toString('hex'));
    await fsp.mkdir(directory, { recursive: true });
    const factory = require(args['--module']);
    const module = setModuleBits(await factory({ wasmBinary: require('./read_wasm').readWasm(args['--module']) }), factory);
    const NetWxFileFlow = module.NetFileTransfer;
    assert.equal(typeof NetWxFileFlow, 'function', 'Use the generated NetPeer file facade');
    const expected = Buffer.from(Array.from({ length: 2357 }, (_, index) => (index * 17) & 255));
    const hash = crypto.createHash('sha256').update(expected).digest();
    const source = path.join(directory, 'source.bin');
    await fsp.writeFile(source, expected, { flag: 'wx' });
    const reports = [];
    for (const direction of [1, 2]) for (const batch of [false, true]) {
        const start = performance.now();
        const part = path.join(directory, 'direction-' + direction + '-' + batch + '.part');
        const final = path.join(directory, 'direction-' + direction + '-' + batch + '.bin');
        let reading;
        let writing;
        let readClosed = false;
        let writeClosed = false;
        const metadata = Buffer.alloc(160);
        metadata.write('NFI2');
        for (const [offset, value] of [[4, 2], [8, direction], [12, 2], [16, 1024], [20, 2]]) metadata.writeUInt32BE(value, offset);
        metadata.writeBigUInt64BE(BigInt(expected.length), 24);
        metadata.writeBigUInt64BE(0xfedcba9876543200n + BigInt(direction), 40);
        metadata.writeBigUInt64BE(BigInt(Math.floor(Date.now() / 1000) + 60), 48);
        crypto.randomBytes(16).copy(metadata, 56);
        crypto.randomBytes(32).copy(metadata, 72);
        hash.copy(metadata, 104);
        const queue = [];
        let sender;
        let receiver;
        const writes = [];
        let durable = 0;
        let written = 0;
        const makeClient = target => ({ runtime: { module }, ready: true, disposed: false,
            options: { clock: () => Math.floor(performance.now()) }, schedulePump() {},
            sendFrame(fields, bytes) {
                if (target === 'sender' && fields[0] === 10) assert.equal(durable, written, 'ACK waits for actual flush');
                queue.push({ target, frame: { kind: fields[0], product: fields[1],
                requestLow: fields[2], requestHigh: fields[3], type: fields[4], payload: bytes.slice() } }); },
            fail(error) { throw error; } });
        let transferError;
        try {
            reading = await fsp.open(source, 'r');
            writing = await fsp.open(part, 'wx+');
        sender = new NetWxFileFlow(makeClient('receiver'), new Uint8Array(metadata), 4, true, {
            async read(offset, size) {
                const bytes = Buffer.alloc(size);
                const result = await reading.read(bytes, 0, size, offset);
                assert.equal(result.bytesRead, size);
                return new Uint8Array(bytes);
            },
            async close() { if (!readClosed) { await reading.close(); readClosed = true; } }
        });
        receiver = new NetWxFileFlow(makeClient('sender'), new Uint8Array(metadata), 4, false, {
            maxWriteBytes: batch ? 2048 : 1024,
            async read(offset, size) {
                const bytes = Buffer.alloc(size);
                const result = await writing.read(bytes, 0, size, offset);
                assert.equal(result.bytesRead, size);
                return new Uint8Array(bytes);
            },
            async write(offset, bytes) {
                writes.push(bytes.length);
                const result = await writing.write(bytes, 0, bytes.length, offset);
                assert.equal(result.bytesWritten, bytes.length);
                written = offset + bytes.length;
            },
            async flush() {
                await new Promise(resolve => setTimeout(resolve, 3));
                await writing.sync();
                durable = written;
            },
            async close() { if (!writeClosed) { await writing.close(); writeClosed = true; } },
            async commit() { await fsp.rename(part, final); }
        });
            sender.poll(); receiver.poll();
            while (!sender.done() || !receiver.done()) {
                if (performance.now() - start >= 5000) throw new Error('Basic file host test deadline');
                for (let count = 0; queue.length && count < 16; ++count) {
                    const item = queue[0];
                    // Deliver a complete negotiated window in one socket turn,
                    // followed by the short tail, as a coalesced TCP read does.
                    if (batch && item.target === 'receiver' && item.frame.payload.length === 1112 && queue.length < 2 && count === 0) break;
                    if (!(item.target === 'receiver' ? receiver : sender).accept(item.frame)) break;
                    queue.shift();
                }
                sender.poll();
                if (!batch) receiver.poll();
                await new Promise(resolve => setTimeout(resolve, 1));
            }
            assert.ok(performance.now() - start < 5000, 'Basic file host completed after deadline');
            assert.equal(sender.terminal, 0);
            assert.equal(receiver.terminal, 0);
            assert.deepEqual(await Promise.all([sender.wait(), receiver.wait()]), [0, 0]);
            assert.deepEqual(await fsp.readFile(final), expected);
            assert.equal(queue.length, 0);
            assert.ok(writes.every(size => size <= (batch ? 2048 : 1024)));
            if (batch) assert.ok(writes.some(size => size > 1024), 'The shared core combines multiple DATA frames');
            reports.push({ direction, batch, writes, state: 'PASS', elapsed_ms: Math.round(performance.now() - start) });
        } catch (error) {
            transferError = error;
        } finally {
            // Wait for any real host IO before closing its file handle, even after partial construction.
            for (const flow of [sender, receiver]) if (flow) {
                try { flow.cancel(); } catch (error) { transferError = transferError || error; }
            }
            const settled = await Promise.allSettled([sender, receiver].filter(Boolean).map(flow => flow.wait()));
            for (const result of settled) if (result.status === 'rejected') transferError = transferError || result.reason;
            for (const [handle, closed] of [[reading, readClosed], [writing, writeClosed]]) if (handle && !closed) {
                try { await handle.close(); } catch (error) { transferError = transferError || error; }
            }
        }
        if (transferError) throw transferError;
        let releaseRead;
        let closed = 0;
        const cancelled = new NetWxFileFlow(makeClient('receiver'), new Uint8Array(metadata), 4, true, {
            read: () => new Promise(resolve => { releaseRead = resolve; }),
            async close() { ++closed; }
        });
        cancelled.poll();
        await Promise.resolve();
        assert.equal(typeof releaseRead, 'function');
        cancelled.cancel();
        assert.equal(cancelled.done(), false, 'Cancellation must wait for the outstanding host read');
        assert.equal(closed, 0);
        releaseRead(new Uint8Array(1024));
        assert.equal(await cancelled.wait(), -10);
        assert.equal(closed, 1);
        assert.equal(cancelled.done(), true);
        reports.push({ direction, batch, name: 'cancel during host read settles directly after close', state: 'PASS' });
        let failedClosed = 0;
        const hostError = new Error('ENOSPC: host filesystem quota exceeded');
        const failed = new NetWxFileFlow(makeClient('unused'), new Uint8Array(metadata), 4, true, {
            async read() { throw hostError; },
            async close() { ++failedClosed; }
        });
        failed.poll();
        assert.equal(await failed.wait(), -7);
        assert.equal(failed.error, hostError, 'Preserve the actual host cause for bounded quota recovery');
        assert.equal(failedClosed, 1);
        assert.equal(failed.done(), true);
        reports.push({ direction, batch, name: 'host filesystem failure retains cause after close', state: 'PASS' });
        if (direction === 2) {
            // Empty immutable file reaches the real C++ END/commit handshake
            // without unrelated data writes. Hold either flush or close, cancel,
            // then release the host operation: the final name must not appear.
            const emptyInfo = Buffer.from(metadata);
            emptyInfo.writeBigUInt64BE(0n, 24);
            crypto.createHash('sha256').update(Buffer.alloc(0)).digest().copy(emptyInfo, 104);
            const cancelPart = path.join(directory, 'cancel-commit-' + batch + '.part');
            const cancelFinal = path.join(directory, 'cancel-commit-' + batch + '.bin');
            await fsp.writeFile(cancelPart, Buffer.alloc(0), { flag: 'wx' });
            let release, enter, commits = 0, closes = 0;
            const entered = new Promise(resolve => { enter = resolve; });
            const gate = () => new Promise(resolve => { release = resolve; enter(); });
            let emptySender;
            let emptyReceiver;
            try {
            emptySender = new NetWxFileFlow(makeClient('receiver'), new Uint8Array(emptyInfo), 4, true, {
                async read() { throw new Error('Empty file must not read data'); }, async close() {}
            });
            emptyReceiver = new NetWxFileFlow(makeClient('sender'), new Uint8Array(emptyInfo), 4, false, {
                async read() { throw new Error('Empty file must not read data'); }, async write() {},
                async flush() { if (!batch) await gate(); },
                async close() { ++closes; if (batch) await gate(); },
                async commit() { ++commits; await fsp.rename(cancelPart, cancelFinal); }
            });
                queue.length = 0;
                emptySender.poll();
                assert.equal(queue.length, 1);
                assert.equal(emptyReceiver.accept(queue.shift().frame), true);
                await entered;
                emptyReceiver.cancel();
                release();
                assert.equal(await emptyReceiver.wait(), -10);
                assert.equal(commits, 0, 'Cancellation before publication must not call commit');
                assert.equal(fs.existsSync(cancelFinal), false);
                assert.equal(closes, 1, 'Cancellation closes the host exactly once');
                reports.push({ direction, batch, name: 'cancel during final ' + (batch ? 'close' : 'flush') + ' prevents publication', state: 'PASS' });
            } finally {
                if (release) release();
                for (const flow of [emptySender, emptyReceiver]) if (flow) flow.cancel();
                await Promise.all([emptySender, emptyReceiver].filter(Boolean).map(flow => flow.wait()));
                queue.length = 0;
            }
        }
    }
    const deadlineFailures = [];
    for (const phase of ['read', 'data', 'ack', 'flush', 'close', 'commit', 'write', 'write-start', 'cancel-write-start']) {
        for (const elapsed of phase === 'cancel-write-start' ? [0] : [999, 1000, 1001]) {
            try {
                await fileDeadlineScenario(module, directory, phase, elapsed);
                reports.push({ name: 'file deadline ' + phase, elapsed, state: 'PASS' });
            } catch (error) {
                deadlineFailures.push(error);
                reports.push({ name: 'file deadline ' + phase, elapsed, state: 'FAIL', error: error.message });
                console.error('FILE_DEADLINE_FAIL', phase, elapsed, error.message);
            }
        }
    }
    await fsp.writeFile(args['--report'], JSON.stringify({ engine: 'Node WebAssembly + shared C++ file flow + async native test filesystem',
        artifacts: directory, cases: reports }, null, 2));
    if (deadlineFailures.length) throw new Error('File deadline failures: ' + deadlineFailures.length);
    console.log('Wasm file host bridge: ' + reports.length + '/' + reports.length + ' PASS');
}

process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack); process.exitCode = 1; });