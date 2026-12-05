'use strict'

const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const assert = require('node:assert/strict')
const { createRequire } = require('node:module')

// 每条终态只在该用例所有独立预期已检查后发布；异常退出不会伪造完整报告。
const reportRows = []
const reportRow = (id, state = 'PASS') => reportRows.push({ id, state })

// A ready connection must wake at once for business data/ACKs, even if it has
// already armed a long heartbeat timer. Fake time checks this contract directly.
for (const [file, className, method, timerKey] of [
  ['NetWxClient.js', 'NetWxClient', 'schedulePump', 'pumpTimer'],
  ['NetWxGatewaySocket.js', 'NetWxGatewaySocket', 'schedule', 'timer']
]) {
  let now = 0, serial = 0, calls = 0
  const pending = new Map()
  const microtasks = []
  const filename = path.resolve(__dirname, file)
  const module = { exports: {} }
  vm.runInNewContext(fs.readFileSync(filename, 'utf8'), { module, exports: module.exports,
    require: createRequire(filename), console,
    Promise: { resolve: () => ({ then(callback) { microtasks.push(callback) } }) },
    setTimeout(callback, delay) { const id = ++serial; pending.set(id, { at: now + delay, callback }); return id },
    clearTimeout(id) { pending.delete(id) }
  }, { filename })
  const value = Object.create(module.exports[className].prototype)
  Object.assign(value, { options: { clock: () => now }, disposed: false, closed: false,
    [timerKey]: null, pumpTimerAt: 0, timerAt: 0, pumpQueued: false, pump() { calls++ } })
  if (method === 'schedulePump') {
    // This is the exact legacy idle state established by pump().
    value[timerKey] = ++serial
    value.pumpTimerAt = 1000
    pending.set(serial, { at: 1000, callback() { value[timerKey] = null; value.pump() } })
  } else value[method](25)
  value[method](0)
  assert.equal(pending.size, 0, file + ': replaced timer must be cancelled')
  assert.equal(microtasks.length, 1, file + ': immediate work must not depend on a clamped timer')
  value[method](0)
  assert.equal(microtasks.length, 1, file + ': repeated wakeups must coalesce')
  microtasks.shift()()
  assert.equal(calls, 1)
  assert.equal(value[timerKey], null)
  value[method](25)
  value[method](10)
  value[method](50)
  assert.equal(pending.size, 1)
  assert.equal(Array.from(pending.values())[0].at, 10, 'Later retries must not postpone an earlier deadline')
  value[method](0)
  value.disposed = value.closed = true
  microtasks.shift()()
  assert.equal(calls, 1, 'Disposed connection must ignore an already queued microtask')
  reportRow('timer:' + className)
  console.log('PASS ' + file + ' timer-independent wakeup, coalescing, earliest retry and disposal')
}

// 仅验证测试适配器自身的时序。协议包装器是明确的受控边界，
// 不把这些结果计作TLS、目录解析器或真实微信环境通过。
function adapterClass(file, name, replacement) {
  const filename = path.resolve(__dirname, file)
  const module = { exports: {} }, realRequire = createRequire(filename)
  vm.runInNewContext(fs.readFileSync(filename, 'utf8'), {
    module, exports: module.exports, Uint8Array, DataView,
    require: id => replacement && replacement[id] || realRequire(id),
    setTimeout() { return 1 }, clearTimeout() {}, console
  }, { filename })
  return module.exports[name]
}

const Client = adapterClass('NetWxClient.js', 'NetWxClient')
for (const phase of ['arrival', 'control']) {
  for (const at of [60999, 61000, 61001]) {
    let now = phase === 'arrival' ? at : 60998
    const client = new Client({ clock: () => now, runtime: {} })
    client.lastPing = 1000
    client.pingOutstanding = true
    client.pingLow = 3
    client.pingHigh = 0
    let calls = 0
    client.requests = { control() { ++calls; if (phase === 'control') now = at; return null } }
    const frame = { kind: 8, requestLow: 3, requestHigh: 0 }
    let failure
    try { client.acceptBusiness(frame, now) } catch (error) { failure = error }
    if (at >= 61000) {
      assert.match(failure && failure.message || '', /心跳超时/, phase + ': late PONG must fail')
      assert.equal(client.pingOutstanding, true, 'Late PONG cannot clear the original wait')
    } else {
      assert.equal(failure, undefined)
      assert.equal(client.pingOutstanding, false)
      assert.equal(client.lastPong, at)
    }
    assert.equal(calls, phase === 'arrival' && at >= 61000 ? 0 : 1)
    reportRow('heartbeat:' + phase + ':' + at)
  }
}
console.log('PASS six heartbeat arrival/control deadline boundaries')

for (const phase of ['arrival', 'decode', 'callback']) {
  for (const at of [5999, 6000, 6001]) {
    let now = phase === 'arrival' ? at : 5998, callbacks = 0, constructed = 0, disposed = 0
    class DirectoryBoundary {
      constructor() { ++constructed }
      points() { if (phase === 'decode') now = at; return [] }
      cache() { return new Uint8Array(0) }
      dispose() { ++disposed }
    }
    const Gateway = adapterClass('NetWxGatewaySocket.js', 'NetWxGatewaySocket',
      { './NetInterfaceDirectory': { NetInterfaceDirectory: DirectoryBoundary } })
    const socket = new Gateway({}, { serviceId: 7, createSocket() {}, clock: () => now,
      onNodes() { ++callbacks; if (phase === 'callback') now = at } })
    socket.directoryRequest = 7
    socket.directorySentAt = 1000
    let failure
    try { socket.management({ fields: [4, 0, 7, 0, 0x4e470001], bytes: new Uint8Array(0) }) }
    catch (error) { failure = error }
    if (at >= 6000) {
      assert.match(failure && failure.message || '', /节点列表刷新超时/, phase + ': late directory must fail')
      assert.equal(socket.directoryRequest, 7, 'Failure retains the unresolved request until close')
      assert.equal(socket.directoryAt, 0, 'Expired refresh cannot update its successful observation time')
    } else {
      assert.equal(failure, undefined)
      assert.equal(socket.directoryRequest, 0)
      assert.equal(socket.directoryAt, at)
    }
    assert.equal(callbacks, at < 6000 || phase === 'callback' ? 1 : 0)
    assert.equal(disposed, constructed, 'Parsed directory temporary must always be released')
    reportRow('directory:' + phase + ':' + at)
  }
}
console.log('PASS nine directory arrival/decode/callback deadline boundaries')



// 管理socket的EOF必须跨越64步推进预算排空尾部；明确替代协议边界，不冒充真实TLS。
for (const count of [64, 65, 130]) {
  for (const terminal of ['close', 'error']) {
    const callbacks = {}, seen = []
    let rawEnded = false, linkDestroyed = 0, creditDestroyed = 0, closes = 0, errors = 0
    class TailLink {
      constructor() { this.records = [] }
      feed(bytes) { if (bytes.length) this.records.push(bytes[0]); return bytes.length ? 1 : 0 }
      progress() { return 2 }
      drainInput() {
        if (this.records.length) return 2
        const error = new Error('controlled drained EOF'); error.code = -8; throw error
      }
      takeControl() { return null }
      takeRecord() {
        if (!this.records.length) return null
        return { fields: [3, 7, 1, 0], bytes: Uint8Array.of(this.records.shift()) }
      }
      sendControl() { assert.equal(rawEnded, false, 'EOF starts no new control output'); return false }
      sendRecord() { assert.equal(rawEnded, false, 'EOF starts no new business output'); return false }
      pullOutput() { assert.equal(rawEnded, false, 'EOF does not drain output into a dead socket'); return null }
      dispose() { ++linkDestroyed }
    }
    class TailCredit {
      received() {}
      pending() { return 0 }
      available() { return 0 }
      dispose() { ++creditDestroyed }
    }
    const raw = { connect() { callbacks.Connect() }, write() { throw new Error('unexpected raw write') }, close() { ++closes } }
    for (const name of ['Connect', 'Message', 'Error', 'Close']) {
      raw['on' + name] = callback => { callbacks[name] = callback }
      raw['off' + name] = () => {}
    }
    const Gateway = adapterClass('NetWxGatewaySocket.js', 'NetWxGatewaySocket', {
      './NetInterfaceLink': { NetInterfaceLink: TailLink }, './NetInterfaceCredit': { NetInterfaceCredit: TailCredit }
    })
    const socket = new Gateway({ random: new Uint8Array(4096), randomOffset: 0 },
      { serviceId: 7, createSocket: () => raw, clock: () => 1000 })
    socket.onMessage(event => seen.push(new Uint8Array(event.message)[0]))
    socket.onError(() => { ++errors; assert.equal(seen.length, count, 'all received records precede terminal') })
    let terminals = 0
    socket.onClose(() => { ++terminals })
    socket.connect({address: '127.0.0.1', port: 1})
    socket.ready = true; socket.step = 4; socket.directoryAt = 1000
    const bytes = Uint8Array.from({length: count}, (_, index) => index % 251)
    callbacks.Message({message: bytes.buffer})
    rawEnded = true
    if (terminal === 'error') callbacks.Error({errMsg: 'controlled raw EOF'})
    else callbacks.Close()
    // 迟到输入和重复终态不能重新接纳或制造第二次通知。
    callbacks.Message({message: Uint8Array.of(255).buffer})
    callbacks.Close()
    for (let step = 0; step < 8 && !socket.closed; ++step) socket.pump()
    assert.deepEqual(seen, Array.from(bytes))
    assert.equal(socket.closed, true)
    assert.equal(errors, 1); assert.equal(terminals, 1); assert.equal(closes, 1)
    assert.equal(linkDestroyed, 1); assert.equal(creditDestroyed, 1)
    reportRow('tail:' + count + ':' + terminal)
  }
}
console.log('PASS six management adapter EOF-tail and error-tail scenarios across the 64-step budget')


// EOF排空的固定5秒期限包括解码和用户回调耗时；0是合法起始时刻。
// 只替代管理连接的协议边界，独立预期是：到期后不得开始下一次交付。
let drainDeadlineFailures = 0
for (const phase of ['arrival', 'feed', 'progress', 'control', 'record', 'callback']) {
  for (const at of [4999, 5000, 5001]) {
    try {
      let advancing = false
      let now = 0, linkDisposed = 0, creditDisposed = 0, rawClosed = 0, errors = 0, closed = 0
      const callbacks = {}, seen = []
      class DeadlineLink {
        constructor() { this.records = [] }
        feed(bytes) {
          this.records.push(...bytes)
          if (advancing && phase === 'feed') now = at
          return bytes.length
        }
        progress() { return 2 }
        drainInput() {
          if (advancing && phase === 'progress') now = at
          if (this.records.length) return 2
          throw new Error('controlled drained input')
        }
        takeControl() { if (advancing && phase === 'control') now = at; return null }
        takeRecord() {
          if (advancing && phase === 'record') now = at
          return this.records.length ? { fields: [3, 7, 1, 0], bytes: Uint8Array.of(this.records.shift()) } : null
        }
        sendControl() { return false }
        sendRecord() { throw new Error('EOF must not start output') }
        pullOutput() { return null }
        dispose() { ++linkDisposed }
      }
      class DeadlineCredit {
        received() {}
        pending() { return 0 }
        available() { return 0 }
        dispose() { ++creditDisposed }
      }
      const raw = { connect() { callbacks.Connect() }, write() { throw new Error('unexpected raw write') }, close() { ++rawClosed } }
      for (const name of ['Connect', 'Message', 'Error', 'Close']) {
        raw['on' + name] = callback => { callbacks[name] = callback }
        raw['off' + name] = () => {}
      }
      const Gateway = adapterClass('NetWxGatewaySocket.js', 'NetWxGatewaySocket', {
        './NetInterfaceLink': { NetInterfaceLink: DeadlineLink }, './NetInterfaceCredit': { NetInterfaceCredit: DeadlineCredit }
      })
      const socket = new Gateway({ random: new Uint8Array(4096), randomOffset: 0 },
        { serviceId: 7, createSocket: () => raw, clock: () => now })
      socket.onMessage(event => {
        seen.push(new Uint8Array(event.message)[0])
        if (advancing && phase === 'callback') now = at
      })
      socket.onError(event => { ++errors; assert.equal(event.errMsg, 'first EOF') })
      socket.onClose(() => { ++closed })
      socket.connect({address: '127.0.0.1', port: 1})
      socket.ready = true; socket.step = 4; socket.pumping = true
      callbacks.Message({message: Uint8Array.of(11, 29).buffer})
      callbacks.Error({errMsg: 'first EOF'})
      advancing = true
      now = phase === 'arrival' ? at : 0
      callbacks.Close() // 重复EOF不能重置原期限或覆盖原错误。
      socket.pumping = false
      socket.pump()
      const expected = at < 5000 ? [11, 29] : phase === 'callback' ? [11] : []
      assert.deepEqual(seen, expected, phase + ' at=' + at + ': no new delivery may begin at/after EOF cutoff')
      assert.equal(errors, 1); assert.equal(closed, 1); assert.equal(rawClosed, 1)
      assert.equal(linkDisposed, 1); assert.equal(creditDisposed, 1)
      assert.equal(socket.canWrite(1), false)
      callbacks.Message({message: Uint8Array.of(99).buffer})
      socket.pump()
      assert.deepEqual(seen, expected)
      reportRow('eof:' + phase + ':' + at)
      console.log('PASS management EOF deadline ' + phase + ' at=' + at)
    } catch (error) {
      ++drainDeadlineFailures
      reportRow('eof:' + phase + ':' + at, 'FAIL')
      console.error('FAIL management EOF deadline ' + phase + ' at=' + at + ': ' + error.message)
    }
  }
}
if (drainDeadlineFailures) process.exitCode = 1
console.log('MANAGEMENT_EOF_DEADLINE total=18 failed=' + drainDeadlineFailures)

// 独立验证微信文件样例适配器的JS正文借用期；协议入口为显式替身，
// 不把本组计作C++文件协议、持久化或真实设备的运行证据。
async function fileWriteOwnership() {
  const { NetWxFileFlow } = require('./NetWxFileFlow')
  async function settled(predicate, message) {
    for (let step = 0; step < 64 && !predicate(); ++step) await Promise.resolve()
    assert.ok(predicate(), message)
  }
  for (const bits of [32, 64]) {
    for (const mode of ['success', 'write-error', 'flush-error', 'cancel-write', 'cancel-flush']) {
      const heap = new Uint8Array(70000), words = new Uint32Array(heap.buffer)
      heap.fill(0x5a, 512, 544)
      let offered = false, retained, phase, release, writes = 0, flushed = 0, confirmed = 0, closed = 0, destroyed = 0, freed = 0
      const gate = new Promise(resolve => { release = resolve })
      const module = { HEAPU8: heap, HEAPU32: words, wasmBits: bits,
        _netTestInterfaceFileFlowProgress: () => 0,
        _netTestInterfaceFileFlowWrite: () => {
          if (offered) return 0
          offered = true
          words.set([0, 0, 32], 16)
          words.set(bits === 64 ? [512, 0] : [512], 22)
          return 2
        },
        _netTestInterfaceFileFlowWritten: () => { ++confirmed; return 0 },
        _netTestInterfaceFileFlowTakeCommit: () => 0,
        _netTestInterfaceFileFlowPeek: () => 0,
        _netTestInterfaceFileFlowCancel: () => 0,
        _netTestInterfaceFileFlowDestroy: () => { ++destroyed },
        _free: () => { ++freed }
      }
      const flow = Object.create(NetWxFileFlow.prototype)
      Object.assign(flow, { module, memory: 64, handle: 1, sender: false, busy: false, closed: false,
        timer: null, primeOffset: 0, resume: 0, stream: [1, 0], product: 101, terminal: null,
        client: { options: { clock: () => 1000 }, ready: false, schedulePump() {} },
        schedule() {},
        io: {
          async write(offset, bytes) {
            ++writes; phase = 'write'; retained = bytes
            assert.equal(offset, 0); assert.equal(bytes.length, 32)
            assert.ok(bytes.every(byte => byte === 0x5a))
            if (mode === 'cancel-write') await gate
            assert.ok(bytes.every(byte => byte === 0x5a), 'In-flight write still owns intact plaintext')
            if (mode === 'write-error') throw new Error('injected write failure')
          },
          async flush() {
            ++flushed; phase = 'flush'
            if (mode === 'cancel-flush') await gate
            assert.ok(retained.every(byte => byte === 0x5a), 'Flush has not returned its borrow')
            if (mode === 'flush-error') throw new Error('injected flush failure')
          },
          async close() {
            ++closed
            assert.ok(retained.every(byte => byte === 0), 'Close observes the settled copy already wiped')
          }
        } })
      flow.completed = new Promise(resolve => { flow.resolveCompleted = resolve })
      flow.poll()
      await settled(() => phase === (mode === 'cancel-flush' ? 'flush' : 'write'), 'Write must actually start')
      if (mode.startsWith('cancel-')) {
        flow.cancel(-10)
        assert.equal(closed, 0, 'Cancel must not close an in-flight borrow')
        assert.ok(retained.every(byte => byte === 0x5a), 'Cancel cannot wipe memory still borrowed by I/O')
        release()
      }
      await settled(() => !flow.busy, 'Host job settles without timers')
      assert.ok(retained.every(byte => byte === 0), 'Every settled plaintext copy must be wiped')
      assert.equal(writes, 1)
      // A cancelled write may settle its existing borrow, but starts no new flush.
      assert.equal(flushed, mode === 'write-error' || mode === 'cancel-write' ? 0 : 1)
      assert.equal(confirmed, mode === 'success' ? 1 : 0)
      if (!flow.closed) flow.cancel(-10)
      await settled(() => flow.done(), 'Cancellation releases owned module memory')
      assert.equal(closed, 1); assert.equal(destroyed, 1); assert.equal(freed, 1)
      reportRow('file-borrow:' + bits + ':' + mode)
    }
  }
  console.log('PASS ten file-adapter plaintext success/failure/cancellation ownership scenarios')
}
fileWriteOwnership().then(() => {
  console.log('NET_TEST_REPORT ' + JSON.stringify({ suite: 'wx-schedule', complete: true, rows: reportRows }))
}).catch(error => { console.error(error); process.exitCode = 1 })