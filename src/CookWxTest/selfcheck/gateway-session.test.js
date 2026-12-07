'use strict'

const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const A = require('../lib/wasmProject').load('cache/AccountProtocol')

// Only Cook's adapter is under test here. Account outcomes and transport timing
// are controlled fixtures, never evidence of authentication or real TCP success.
let accountSerial = 0
class AccountFixture {
  constructor() { this.handle = ++accountSerial; this.generation = [0, 0] }
  setConnection(low, high) { this.generation = [low, high] }
  dispose() { this.handle = 0 }
}

function deferred() {
  let resolve, reject
  const promise = new Promise((yes, no) => { resolve = yes; reject = no })
  return { promise, resolve, reject }
}

function fixture(t) {
  const file = path.join(require('../lib/wasmProject').root(), 'utils/cookGatewayClient.js')
  const sandbox = { module: { exports: {} }, setTimeout, clearTimeout,
    require(name) {
      return name === '../network/NetAccountClient' ? { NetAccountClient: AccountFixture } : require(path.resolve(path.dirname(file), name))
    } }
  vm.runInNewContext(fs.readFileSync(file, 'utf8'), sandbox, { filename: file })
  const client = new sandbox.module.exports.CookGatewayClient({ runtime: {}, product: 100, clock: () => 0 })
  const ready = (userId = 'first') => {
    client.network = { ready: true, disposed: false, connect() { return Promise.resolve(this) }, dispose() { this.disposed = true } }
    client.connection = [client.connection[0] + 1, 0]
    client.account.setConnection(...client.connection)
    client.hasIdentity = true
    client.lastSessionMarker = userId + ':session'
    client.publish({ connected: true, userId, sessionMarker: client.lastSessionMarker, userCategory: 'normal' })
  }
  ready()
  t.after(() => client.dispose())
  return { client, ready }
}

async function began(client, pending, action = () => client.request({ url: '/api/videos/segment' })) {
  const entered = deferred()
  client.account.request = () => { entered.resolve(); return pending.promise }
  const result = action()
  // Attach before arranging rejection so a negative baseline remains a normal
  // assertion failure rather than an unhandled rejection in the test runner.
  result.catch(() => {})
  await entered.promise
  return { result }
}

test('211 取消当前片段预检不清空已验证身份', async t => {
  const { client } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending)
  pending.reject(Object.assign(new Error('cancelled'), { status: 4 }))
  await assert.rejects(result)
  assert.equal(client.snapshot().connected, true)
  assert.equal(client.hasIdentity, true)
})

test('212 普通RPC超时不清空健康连接的身份', async t => {
  const { client } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending)
  pending.reject(Object.assign(new Error('timeout'), { status: 3 }))
  await assert.rejects(result)
  assert.equal(client.snapshot().userId, 'first')
  assert.equal(client.snapshot().connected, true)
})

test('213 旧账号认证失败不能注销新账号', async t => {
  const { client, ready } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending)
  client.forget()
  ready('second')
  const account = client.account
  pending.reject(Object.assign(new Error('old unauthorized'), { accountResult: A.ACCOUNT_UNAUTHORIZED }))
  await assert.rejects(result)
  assert.equal(client.account, account)
  assert.equal(client.snapshot().userId, 'second')
  assert.equal(client.hasIdentity, true)
})

test('214 同一协调器旧TLS失败不能清空新TLS身份', async t => {
  const { client } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending)
  client.account.setConnection(...client.nextConnection())
  client.publish({ connected: true, userId: 'reconnected', userCategory: 'normal' })
  pending.reject(new Error('old transport failed'))
  await assert.rejects(result)
  assert.equal(client.snapshot().userId, 'reconnected')
  assert.equal(client.snapshot().connected, true)
})

test('215 旧TLS成功回报不能进入当前身份应用入口', async t => {
  const { client } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending)
  let applied = 0
  client.applyState = () => { applied++ }
  client.account.setConnection(...client.nextConnection())
  pending.resolve({ state: new Uint8Array(), response: new Uint8Array() })
  await assert.rejects(result)
  assert.equal(applied, 0)
})

test('216 旧恢复失败不能覆盖已完成的新一代恢复', async t => {
  const { client } = fixture(t)
  const first = deferred()
  const second = deferred()
  const replies = [first, second]
  client.account.request = () => replies.shift().promise
  client.applyState = () => client.publish({ connected: true, userId: 'restored', userCategory: 'normal' })
  client.activate(client.network)
  const old = client.restoring
  client.activate(client.network)
  const current = client.restoring
  second.resolve({})
  await current
  first.reject(new Error('old refresh failed'))
  await assert.rejects(old)
  assert.equal(client.snapshot().userId, 'restored')
  assert.equal(client.hasIdentity, true)
})

test('217 直接Account请求的旧代成功同样不能更新页面', async t => {
  const { client } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending, () => client.accountRequest(A.ACCOUNT_QUERY_STATE))
  let applied = 0
  client.applyState = () => { applied++ }
  client.account.setConnection(...client.nextConnection())
  pending.resolve({})
  await assert.rejects(result)
  assert.equal(applied, 0)
})

test('218 当前代认证拒绝仍清除凭据和在线身份', async t => {
  const { client } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending)
  pending.reject(Object.assign(new Error('unauthorized'), { accountResult: A.ACCOUNT_UNAUTHORIZED }))
  await assert.rejects(result)
  assert.equal(client.hasIdentity, false)
  assert.equal(client.snapshot().connected, false)
  assert.equal(client.lastSessionMarker, '')
})

function appFixture({ connected = false, retained = true, failure = null, rejectedIdentity = false } = {}) {
  let definition, calls = 0, cleared = 0, redirects = 0
  const gateway = { setForeground() {}, hasSession: () => connected, canRestoreSession: () => retained,
    disconnect() { connected = false }, getClient: async () => ({ request: async () => {
      calls++
      if (rejectedIdentity) retained = false
      if (failure) throw failure
      return { statusCode: 200 }
    } }) }
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, '../../CookWx/app.js'), 'utf8'), {
    App(value) { definition = value }, setTimeout, clearTimeout,
    wx: { reLaunch() { redirects++ } },
    require(name) {
      if (name === './utils/runtimeErrors') return { install() {}, onAppError() {}, onAppRejection() {} }
      if (name === './utils/config') return { NETWORK_TRANSPORT: 'gateway' }
      if (name === './utils/api') return { clearSession() { cleared++ } }
      if (name === './utils/httpMediaCache') return { maintain() {}, sweep() {}, cleanup() {} }
      if (name === './utils/voice') return {}
      if (name === './utils/debugLog') return { flush() {} }
      if (name === './utils/cookGateway') return gateway
      throw new Error('Unexpected app dependency: ' + name)
    }
  })
  return { app: definition, counts: () => ({ calls, cleared, redirects }) }
}

test('219 短暂切后台后沿用已在线验证的身份', async () => {
  const { app, counts } = appFixture({ connected: true })
  app.globalData.token = 'prior-online-marker'
  app.onHide()
  await app.onShow()
  await new Promise(resolve => setImmediate(resolve))
  assert.deepEqual(counts(), { calls: 0, cleared: 0, redirects: 0 })
})

test('220 前台恢复临时失败保留可重试凭据', async () => {
  const { app, counts } = appFixture({ failure: new Error('temporarily unavailable') })
  await app.onShow()
  await new Promise(resolve => setImmediate(resolve))
  assert.deepEqual(counts(), { calls: 1, cleared: 0, redirects: 0 })
})

test('221 前台恢复认证拒绝后回到登录', async () => {
  const { app, counts } = appFixture({ connected: false, failure: new Error('unauthorized'), rejectedIdentity: true })
  await app.onShow()
  await new Promise(resolve => setImmediate(resolve))
  assert.deepEqual(counts(), { calls: 1, cleared: 1, redirects: 1 })
})

test('222 冷启动没有内存凭据时不自动恢复身份', async () => {
  const { app, counts } = appFixture({ retained: false })
  await app.onShow()
  await new Promise(resolve => setImmediate(resolve))
  assert.deepEqual(counts(), { calls: 0, cleared: 0, redirects: 0 })
})

test('223 Account时钟错误撤销在线身份但保留重新核验入口', async t => {
  const { client } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending)
  pending.reject(Object.assign(new Error('clock error'), { accountResult: A.ACCOUNT_CLOCK_ERROR }))
  await assert.rejects(result)
  assert.equal(client.snapshot().connected, false)
  assert.equal(client.hasIdentity, true)
})

test('224 SDK撤销过期请求不撤销当前健康身份', async t => {
  const { client } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending)
  pending.reject(Object.assign(new Error('superseded request'), { accountResult: A.ACCOUNT_CANCELLED }))
  await assert.rejects(result)
  assert.equal(client.snapshot().connected, true)
})

test('225 直接会话核验的当前代认证拒绝同样清除凭据', async t => {
  const { client } = fixture(t)
  const pending = deferred()
  const { result } = await began(client, pending, () => client.accountRequest(A.ACCOUNT_REFRESH_SESSION))
  pending.reject(Object.assign(new Error('unauthorized'), { accountResult: A.ACCOUNT_UNAUTHORIZED }))
  await assert.rejects(result)
  assert.equal(client.snapshot().connected, false)
  assert.equal(client.hasIdentity, false)
})

test('226 协议响应异常撤销在线身份但不删除SDK保留的登录凭据', async t => {
  const { client } = fixture(t)
  const account = client.account
  const pending = deferred()
  const { result } = await began(client, pending)
  pending.reject(Object.assign(new Error('invalid account response'), { accountResult: A.ACCOUNT_INVALID }))
  await assert.rejects(result)
  assert.equal(client.snapshot().connected, false)
  assert.equal(client.hasIdentity, true)
  assert.equal(client.account, account)
})

test('退出一代连接立即结束页面等待，SDK延迟收尾不会改写新账号', async t => {
  const { client, ready } = fixture(t)
  const old = deferred()
  const { result } = await began(client, old)
  client.disconnect()
  ready('new-user')
  await assert.rejects(result, error => error.code === 'COOK_GATEWAY_STALE')
  assert.equal(client.transportWaits.size, 0)
  old.resolve({})
  await Promise.resolve()
  assert.equal(client.snapshot().userId, 'new-user')
})
