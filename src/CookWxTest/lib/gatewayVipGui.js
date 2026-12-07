'use strict'

const assert = require('node:assert/strict')
const { until } = require('./wait')
const { solve } = require('../../CookServerTest/CookServerTest/gateway_account_test')

async function gatewayVipGui(mini, reporter) {
  await mini.evaluate(() => getCurrentPages().slice(-1)[0].openVip())
  const read = () => mini.evaluate(() => {
    const page = getCurrentPages().slice(-1)[0]
    return { route: page.route, busy: page.data.busy, error: page.data.error, category: page.data.userCategory,
      level: page.data.vipLevel, math: page.data.mathEnabled, order: page.data.order }
  })
  await until(async () => {
    const state = await read()
    if (state.error) throw new Error('VIP page failed: ' + state.error)
    return state.route === 'pages/vip/vip' && !state.busy && state.math && state.category === 'normal'
  }, 'visible VIP page with authoritative test-channel availability', 20000)
  await mini.evaluate(() => getCurrentPages().slice(-1)[0].createOrder())
  const pending = await until(async () => {
    const state = await read()
    if (state.error) throw new Error('VIP create failed: ' + state.error)
    return !state.busy && state.order && state.order.state === 0 && state.order
  }, 'visible original test order from actual AccountServer', 20000)
  const answer = String(solve(pending.question))
  await mini.evaluate(value => {
    const page = getCurrentPages().slice(-1)[0]
    page.onAnswer({ detail: { value } })
    page.submitAnswer()
  }, answer)
  await until(async () => {
    const state = await read()
    if (state.error) throw new Error('VIP answer failed: ' + state.error)
    return !state.busy && state.order && state.order.state === 1 && state.category === 'vip' && state.level === 1
  }, 'visible confirmed fulfillment and VIP1', 20000)
  const rectangle = await mini.evaluate(() => new Promise(resolve =>
    wx.createSelectorQuery().select('.vip-state').boundingClientRect().exec(values => resolve(values[0]))))
  assert.ok(rectangle && rectangle.width > 0 && rectangle.height > 0)
  reporter.report.cases.push({ id: 101, name: 'Official WeChat member page: real create/answer/fulfillment renders VIP1', pass: true })
  await mini.evaluate(() => { wx.switchTab({ url: '/pages/mine/mine' }) })
  await until(async () => {
    const state = await read()
    return state.route === 'pages/mine/mine' && state.category === 'vip' && state.level === 1
  }, 'return to My page with same authoritative VIP1', 15000)
  reporter.report.cases.push({ id: 102, name: 'Official WeChat switching to My page keeps the authoritative VIP badge synchronized', pass: true })
  reporter.save()
}

module.exports = { gatewayVipGui }