'use strict'

const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const { NetInterfaceRuntime } = require('../lib/wasmProject').load('network/NetInterfaceRuntime')
const { NetInterfaceMessage } = require('../lib/wasmProject').load('network/NetInterfaceMessage')
const { AccountVip } = require('../lib/wasmProject').load('utils/accountVip')
const A = require('../lib/wasmProject').load('cache/AccountProtocol')
const V = require('../lib/wasmProject').load('utils/cookGatewayValues')

const runtimeReady = NetInterfaceRuntime.load(require('../lib/wasmProject').load('network/NetInterfaceAPI'), {
  randomSource: async size => Uint8Array.from(crypto.randomBytes(size)),
  moduleOptions: { noInitialRun: true, wasmBinary: require('../lib/wasmProject').readSdk('NetInterface') }
})

function wire(runtime, fields, times = []) {
  const message = new NetInterfaceMessage(runtime)
  try {
    for (const [key, value] of Object.entries(fields)) {
      if (typeof value === 'string') V.setText(message, Number(key), value)
      else {
        const bytes = new Uint8Array(times.includes(Number(key)) ? 8 : 4)
        const view = new DataView(bytes.buffer)
        if (bytes.length === 8) { view.setUint32(0, value >>> 0, true); view.setUint32(4, Math.floor(value / 4294967296), true) }
        else view.setInt32(0, value, true)
        message.setValue(0, Number(key), bytes.length === 8 ? 2 : 1, bytes)
      }
    }
    return message.encode()
  } finally { message.dispose() }
}

async function fixture() {
  const runtime = await runtimeReady
  const fields = { [A.ACCOUNT_FIELD_ORDER_ID]: 'a'.repeat(32), [A.ACCOUNT_FIELD_QUESTION_ID]: 'b'.repeat(32),
    [A.ACCOUNT_FIELD_QUESTION]: '3 - 5 = ?', [A.ACCOUNT_FIELD_QUESTION_EXPIRES]: 400,
    [A.ACCOUNT_FIELD_FULFILLED_UNTIL]: 0, [A.ACCOUNT_FIELD_ATTEMPTS_LEFT]: 5,
    [A.ACCOUNT_FIELD_ORDER_STATE]: 0, [A.ACCOUNT_FIELD_DURATION_SECONDS]: 180 }
  const calls = []
  const client = { runtime, account: {}, state: { connected: true, userId: 'user1' },
    snapshot() { return this.state }, async ensureConnected() {}, async accountChannels() { return { math: true } },
    async accountFields(operation, parameters) {
      calls.push({ operation, parameters })
      return { response: wire(runtime, fields, [A.ACCOUNT_FIELD_QUESTION_EXPIRES, A.ACCOUNT_FIELD_FULFILLED_UNTIL]) }
    } }
  return { client, fields, calls, vip: new AccountVip(client) }
}

test('227 VIP创建应答丢失后不自动重放，显式重试复用同一幂等键', async () => {
  const f = await fixture()
  const send = f.client.accountFields
  let first = true
  f.client.accountFields = async (...args) => { const result = await send(...args); if (first) { first = false; throw new Error('lost response') } return result }
  await assert.rejects(f.vip.create(), /lost response/)
  assert.equal(f.calls.length, 1)
  await f.vip.create()
  assert.equal(f.calls.length, 2)
  const key = f.calls[0].parameters[A.ACCOUNT_FIELD_IDEMPOTENCY_KEY]
  assert.match(key, /^[a-f0-9]{32}$/)
  assert.equal(f.calls[1].parameters[A.ACCOUNT_FIELD_IDEMPOTENCY_KEY], key)
})

test('228 VIP快速重复操作被拒绝；切换账号后旧成功不能写入新订单', async () => {
  const f = await fixture()
  let release
  const send = f.client.accountFields
  f.client.accountFields = (...args) => new Promise(resolve => { release = async () => resolve(await send(...args)) })
  const pending = f.vip.create()
  pending.catch(() => {})
  while (!release) await new Promise(resolve => setImmediate(resolve))
  await assert.rejects(f.vip.create(), /正在确认/)
  f.vip.reset(); f.client.account = {}; f.client.state.userId = 'user2'
  await release()
  await assert.rejects(pending, /登录已变化/)
  assert.equal(f.vip.snapshot(), null)
})

test('229 VIP答案作为整数发送，确认权益后再次查询权威身份', async () => {
  const f = await fixture()
  await f.vip.create()
  f.fields[A.ACCOUNT_FIELD_ORDER_STATE] = 1
  f.fields[A.ACCOUNT_FIELD_FULFILLED_UNTIL] = 280
  const order = await f.vip.answer('-2')
  assert.equal(order.state, 1)
  const submitted = f.calls.find(call => call.operation === A.ACCOUNT_ANSWER_QUESTION)
  assert.equal(submitted.parameters[A.ACCOUNT_FIELD_ANSWER], -2)
  assert.equal(f.calls.at(-1).operation, A.ACCOUNT_QUERY_STATE)
})

test('230 答错只查询剩余次数，不重复提交答案', async () => {
  const f = await fixture()
  await f.vip.create()
  const send = f.client.accountFields
  f.client.accountFields = async (...args) => {
    if (args[0] === A.ACCOUNT_ANSWER_QUESTION) {
      f.calls.push({ operation: args[0] }); f.fields[A.ACCOUNT_FIELD_ATTEMPTS_LEFT] = 4
      throw Object.assign(new Error('wrong'), { accountResult: A.ACCOUNT_WRONG_ANSWER })
    }
    return send(...args)
  }
  await assert.rejects(f.vip.answer('0'), { accountResult: A.ACCOUNT_WRONG_ANSWER })
  assert.equal(f.vip.snapshot().attempts, 4)
  assert.equal(f.calls.filter(call => call.operation === A.ACCOUNT_ANSWER_QUESTION).length, 1)
})

test('231 已履约但身份查询失败时保留已完成订单，不在前端发放VIP', async () => {
  const f = await fixture()
  await f.vip.create()
  const send = f.client.accountFields
  f.client.accountFields = async (...args) => {
    if (args[0] === A.ACCOUNT_QUERY_STATE) throw new Error('state unavailable')
    f.fields[A.ACCOUNT_FIELD_ORDER_STATE] = 1
    return send(...args)
  }
  await assert.rejects(f.vip.answer('-2'), /state unavailable/)
  assert.equal(f.vip.snapshot().state, 1)
  assert.equal(f.client.state.vipLevel, undefined)
})

test('232 取消后只有显式新订单使用新幂等键；查询不新建订单', async () => {
  const f = await fixture()
  await f.vip.create()
  const firstKey = f.vip.key
  f.fields[A.ACCOUNT_FIELD_ORDER_STATE] = 2
  await f.vip.cancel()
  await f.vip.query()
  assert.equal(f.calls.filter(call => call.operation === A.ACCOUNT_CREATE_MATH_ORDER).length, 1)
  await f.vip.create()
  assert.notEqual(f.vip.key, firstKey)
})

test('233 答案边界、无订单与未登录均不会发送写请求', async () => {
  const f = await fixture()
  for (const value of ['2.5', '2147483648', '-2147483649', '1+1', '']) await assert.rejects(f.vip.answer(value))
  await assert.rejects(f.vip.answer('0'), /先创建/)
  f.client.state = { connected: false, userId: '' }
  await assert.rejects(f.vip.create())
  assert.equal(f.calls.length, 0)
})

test('239 微信强随机源返回ArrayBuffer也能创建订单，空或无效随机数据不能发送', async () => {
  const f = await fixture()
  const runtime = f.client.runtime
  f.client.runtime = Object.assign(Object.create(runtime), {
    randomSource: async () => Uint8Array.from([1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]).buffer
  })
  await f.vip.create()
  assert.equal(f.vip.key, '0102030405060708090a0b0c0d0e0f10')
  f.vip.reset()
  f.client.runtime.randomSource = async () => new ArrayBuffer(16)
  await assert.rejects(f.vip.create(), /订单标识/)
  assert.equal(f.calls.length, 1)
})

test('234 只有连接和缓存UID、没有Account已认证标志时不能提升身份', async t => {
  const runtime = await runtimeReady
  const loadAccountForTest = require('../lib/accountRuntime').loadAccountForTest
  const { CookGatewayClient } = require('../lib/wasmProject').load('utils/cookGatewayClient')
  const client = new CookGatewayClient({ runtime, accountRuntime: await loadAccountForTest(runtime), product: 100, clock: () => 0 })
  t.after(() => client.dispose())
  const bytes = wire(runtime, { [A.ACCOUNT_FIELD_CONNECTED]: 1, [A.ACCOUNT_FIELD_AUTHENTICATED]: 0,
    [A.ACCOUNT_FIELD_USER_ID]: 'cached-user', [A.ACCOUNT_FIELD_LOGIN]: 'cached-login', [A.ACCOUNT_FIELD_SERVER_UTC]: 100,
    [A.ACCOUNT_FIELD_SESSION_EXPIRES]: 500, [A.ACCOUNT_FIELD_VIP_UNTIL]: 200, [A.ACCOUNT_FIELD_VIP_LEVEL]: 1 },
  [A.ACCOUNT_FIELD_SERVER_UTC, A.ACCOUNT_FIELD_SESSION_EXPIRES, A.ACCOUNT_FIELD_VIP_UNTIL])
  const proof = wire(runtime, { [A.ACCOUNT_FIELD_GENERATION]: 'a'.repeat(32) })
  assert.throws(() => client.applyState(bytes, proof, 0), /尚未确认/)
  assert.equal(client.snapshot().userCategory, 'invalid')
})

test('235 本地保守到期后显示普通VIP0，不延长权益且断线立即非法', async t => {
  const runtime = await runtimeReady
  const loadAccountForTest = require('../lib/accountRuntime').loadAccountForTest
  const { CookGatewayClient } = require('../lib/wasmProject').load('utils/cookGatewayClient')
  let now = 0
  const client = new CookGatewayClient({ runtime, accountRuntime: await loadAccountForTest(runtime), product: 100, clock: () => now })
  t.after(() => client.dispose())
  client.network = { ready: true, dispose() {} }
  const bytes = wire(runtime, { [A.ACCOUNT_FIELD_CONNECTED]: 1, [A.ACCOUNT_FIELD_AUTHENTICATED]: 1,
    [A.ACCOUNT_FIELD_USER_ID]: 'user1', [A.ACCOUNT_FIELD_LOGIN]: 'login1', [A.ACCOUNT_FIELD_SERVER_UTC]: 100,
    [A.ACCOUNT_FIELD_SESSION_EXPIRES]: 500, [A.ACCOUNT_FIELD_VIP_UNTIL]: 102, [A.ACCOUNT_FIELD_VIP_LEVEL]: 3,
    [A.ACCOUNT_FIELD_PHONE]: '', [A.ACCOUNT_FIELD_PHONE_DISPLAY]: '未绑定', [A.ACCOUNT_FIELD_PHONE_BOUND]: 0,
    [A.ACCOUNT_FIELD_BIND_PHONE_REQUIRED]: 1, [A.ACCOUNT_FIELD_PASSWORD_CHANGE_REQUIRED]: 0 },
  [A.ACCOUNT_FIELD_SERVER_UTC, A.ACCOUNT_FIELD_SESSION_EXPIRES, A.ACCOUNT_FIELD_VIP_UNTIL])
  const proof = wire(runtime, { [A.ACCOUNT_FIELD_GENERATION]: 'a'.repeat(32) })
  client.applyState(bytes, proof, 0)
  assert.equal(client.snapshot().vipRemainingSeconds, 2)
  now = 3000
  await new Promise(resolve => setTimeout(resolve, 2150))
  assert.equal(client.snapshot().userCategory, 'normal')
  assert.equal(client.snapshot().vipLevel, 0)
  assert.equal(client.snapshot().vipRemainingSeconds, 0)
  client.disconnect()
  assert.equal(client.snapshot().userCategory, 'invalid')
})

test('权威权益拒绝保留登录；旧证明的定时器不能恢复已撤销的会员', async t => {
  const runtime = await runtimeReady
  const { CookGatewayClient } = require('../lib/wasmProject').load('utils/cookGatewayClient')
  const accountRuntime = await require('../lib/accountRuntime').loadAccountForTest(runtime)
  const client = new CookGatewayClient({ runtime, accountRuntime, product: 100, clock: () => 0 })
  t.after(() => client.dispose())
  client.network = { ready: true, dispose() {} }
  const bytes = wire(runtime, { [A.ACCOUNT_FIELD_CONNECTED]: 1, [A.ACCOUNT_FIELD_AUTHENTICATED]: 1,
    [A.ACCOUNT_FIELD_USER_ID]: 'u', [A.ACCOUNT_FIELD_LOGIN]: 'cook', [A.ACCOUNT_FIELD_SERVER_UTC]: 100,
    [A.ACCOUNT_FIELD_SESSION_EXPIRES]: 3600, [A.ACCOUNT_FIELD_VIP_UNTIL]: 101, [A.ACCOUNT_FIELD_VIP_LEVEL]: 1,
    [A.ACCOUNT_FIELD_PHONE]: '', [A.ACCOUNT_FIELD_PHONE_DISPLAY]: '未绑定', [A.ACCOUNT_FIELD_PHONE_BOUND]: 0,
    [A.ACCOUNT_FIELD_BIND_PHONE_REQUIRED]: 1, [A.ACCOUNT_FIELD_PASSWORD_CHANGE_REQUIRED]: 0 },
    [A.ACCOUNT_FIELD_SERVER_UTC, A.ACCOUNT_FIELD_SESSION_EXPIRES, A.ACCOUNT_FIELD_VIP_UNTIL])
  client.applyState(bytes, wire(runtime, { [A.ACCOUNT_FIELD_GENERATION]: 'a'.repeat(32) }), 0)
  assert.equal(client.snapshot().vipLevel, 1)
  client.account.copyState = () => bytes
  client.accountFailure({ accountResult: A.ACCOUNT_VIP_REQUIRED })
  await new Promise(resolve => setTimeout(resolve, 1100))
  assert.equal(client.snapshot().connected, true)
  assert.equal(client.snapshot().vipLevel, 0)
})
