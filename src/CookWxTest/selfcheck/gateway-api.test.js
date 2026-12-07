'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')

function fixture(send) {
  const state = { userId: 'verified-user', token: 'verified-user:session', account: {} }
  const counts = { requests: 0, forget: 0, redirects: 0 }
  const gateway = { hasSession: () => true, scopeMarker: () => 'verified-user:session',
    forget() { counts.forget++ }, request(options) { counts.requests++; queueMicrotask(() => send(options, counts.requests)); return { abort() {} } } }
  const module = { exports: {} }
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, '../../CookWx/utils/api.js'), 'utf8'), {
    module, setTimeout, clearTimeout, getApp: () => ({ globalData: state }),
    wx: { getStorageSync() { return '' }, removeStorageSync() {}, reLaunch() { counts.redirects++ } },
    require(name) {
      if (name === './config') return { NETWORK_TRANSPORT: 'gateway', DEFAULT_REQUEST_MAX_ATTEMPTS: 3 }
      if (name === './debugLog') return { info() {}, warn() {}, error() {} }
      if (name === './cookGateway') return gateway
      if (name === './privateMediaCache') return { clear() {} }
      throw new Error('Unexpected API dependency ' + name)
    }
  })
  return { api: module.exports, state, counts }
}

test('已由Account核验的业务401只报告业务错误，不注销当前账号', async () => {
  const f = fixture(options => options.success({ statusCode: 401, data: { message: 'profile temporarily unavailable' } }))
  await assert.rejects(f.api.getAccount({ maxAttempts: 1 }), /profile temporarily unavailable/)
  assert.equal(f.counts.forget, 0); assert.equal(f.counts.redirects, 0)
  assert.equal(f.state.userId, 'verified-user')
})

test('网关写请求即使指定多次尝试，超时后也不会重放', async () => {
  const f = fixture(options => options.fail({ errMsg: 'accepted operation timed out', status: 3 }))
  await assert.rejects(f.api.voiceFetch('required', { maxAttempts: 3, retryDelayMs: 0 }), /timed out/)
  assert.equal(f.counts.requests, 1)
})

test('普通只读请求临时失败仍可有限重试，不改登录状态', async () => {
  const f = fixture((options, count) => count === 1 ? options.fail({ errMsg: 'temporary transport pressure' }) :
    options.success({ statusCode: 200, data: { ok: true } }))
  assert.equal((await f.api.getAccount({ maxAttempts: 2, retryDelayMs: 0 })).ok, true)
  assert.equal(f.counts.requests, 2); assert.equal(f.counts.forget, 0)
})
