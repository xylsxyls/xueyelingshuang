'use strict'

const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')

function fixture(api) {
  let definition
  const state = { userId: 'user1', connected: true, userCategory: 'normal', vipLevel: 0 }
  const gateway = { snapshot: () => state, scopeMarker: () => state.userId + ':session',
    subscribe(callback) { callback(state); return () => {} } }
  vm.runInNewContext(fs.readFileSync(path.join(__dirname, '../../CookWx/pages/vip/vip.js'), 'utf8'), {
    Page(value) { definition = value }, wx: { navigateTo() {} },
    require(name) {
      if (name.endsWith('/api')) return api
      if (name.endsWith('/cookGateway')) return gateway
      return require(path.resolve(require('../lib/wasmProject').root(), 'pages/vip', name))
    }
  })
  const page = Object.assign({}, definition, { data: JSON.parse(JSON.stringify(definition.data)),
    setData(value) { Object.assign(this.data, value) } })
  page.onLoad(); page.alive = true; page.visibility = 1
  return { page, state }
}

test('236 VIP提交在途重复点击只发一次，页面隐藏擦除答案且不应用旧成功', async () => {
  let calls = 0, resolve
  const { page } = fixture({ answerVipQuestion: () => { calls++; return new Promise(done => { resolve = done }) } })
  page.data.answer = '12'
  const pending = page.submitAnswer()
  await page.submitAnswer()
  assert.equal(calls, 1)
  page.onHide()
  assert.equal(page.data.answer, '')
  resolve({ state: 1, id: 'old-order' })
  await pending
  assert.equal(page.data.order, null)
})

test('237 切换账号后旧VIP状态不能出现在新用户页面', async () => {
  let resolve
  const { page, state } = fixture({ getVipStatus: () => new Promise(done => { resolve = done }) })
  const pending = page.reload()
  state.userId = 'user2'
  resolve({ math: true, order: { id: 'user1-order', state: 1 } })
  await pending
  assert.equal(page.data.order, null)
  assert.equal(page.data.mathEnabled, false)
})

test('238 VIP失败保留原订单确认入口，页面不凭订单成功修改用户类别', async () => {
  const { page } = fixture({ answerVipQuestion: async () => { throw new Error('query failed after fulfillment') },
    getVipOrder: async () => ({ id: 'confirmed-order', state: 1 }) })
  page.data.answer = '12'
  await page.submitAnswer()
  assert.equal(page.data.order.state, 1)
  assert.equal(page.data.orderText, '已完成')
  assert.equal(page.data.userCategory, 'invalid')
  assert.match(page.data.error, /query failed/)
  assert.equal(page.data.busy, false)
})