'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const { CookConnectionRecovery } = require('../lib/wasmProject').load('utils/cookConnectionRecovery')
const A = require('../lib/wasmProject').load('cache/AccountProtocol')
const flush = () => new Promise(resolve => setImmediate(resolve))
function fixture() {
  let observer, attempt = 0, refresh = 0, id = 0
  const timers = new Map()
  const client = { hasIdentity: true, closed: false, state: { connected: false },
    subscribe(fn) { observer = fn; fn(this.state); return () => { observer = null } }, snapshot() { return this.state },
    async ensureConnected() { attempt++ },
    async accountRequest(operation) { assert.equal(operation, A.ACCOUNT_REFRESH_SESSION); refresh++; this.state = { connected: true }; observer(this.state) } }
  const recovery = new CookConnectionRecovery(client, { setTimeout(fn, delay) { timers.set(++id, { fn, delay }); return id }, clearTimeout(key) { timers.delete(key) } })
  const tick = async () => { const timer = timers.values().next().value; timers.clear(); timer.fn(); await flush(); return timer }
  return { recovery, client, timers, tick, emit(state) { client.state = state; observer(state) }, counts: () => ({ attempt, refresh }) }
}
test('内层重连窗口用尽后仍自动恢复连接和在线身份，恢复不重放业务', async () => {
  const f = fixture(); assert.equal(f.timers.size, 1)
  await f.tick(); assert.deepEqual(f.counts(), { attempt: 1, refresh: 1 })
  assert.equal(f.client.snapshot().connected, true); assert.equal(f.timers.size, 0)
  f.recovery.stop()
})
test('离开前台或网络不可用时不重连，网络恢复后空闲页面也可恢复', async () => {
  const f = fixture(); f.recovery.setForeground(false); assert.equal(f.timers.size, 0)
  f.recovery.setAvailable(false); f.recovery.setForeground(true); assert.equal(f.timers.size, 0)
  f.recovery.setAvailable(true); assert.equal(f.timers.size, 1)
  await f.tick(); assert.equal(f.counts().refresh, 1); f.recovery.stop()
})
test('已由网络重连恢复身份时不重复查询，退出后不恢复已撤销凭据', async () => {
  const f = fixture()
  f.client.ensureConnected = async () => f.emit({ connected: true })
  await f.tick(); assert.equal(f.counts().refresh, 0)
  f.client.hasIdentity = false; f.emit({ connected: false }); assert.equal(f.timers.size, 0)
  f.recovery.stop()
})
test('恢复失败按上限退避，停止后晚到失败不能重启恢复循环', async () => {
  const f = fixture(); let fail
  f.client.ensureConnected = async () => { throw new Error('offline') }
  const delays = []
  for (let i = 0; i < 8; i++) delays.push((await f.tick()).delay)
  assert.ok(delays.every(delay => delay >= 1000 && delay <= 30000)); assert.equal(delays.at(-1), 30000)
  f.client.ensureConnected = () => new Promise((resolve, reject) => { fail = reject })
  const pending = f.tick(); f.recovery.stop(); fail(new Error('closed')); await pending
  assert.equal(f.timers.size, 0)
})