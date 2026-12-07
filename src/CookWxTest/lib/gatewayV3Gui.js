'use strict'

const fs = require('node:fs')
const path = require('node:path')
const assert = require('node:assert/strict')
const { Simulator } = require('./simulator')
const { until } = require('./wait')

// Uses the real WeChat runtime, production Wasm/TCP and visible page controls.
async function gatewayV3Gui(config, environment, reporter, port, login, password, userId, video = false, voice = false, vip = false) {
  const settings = { protocol: 3, address: '127.0.0.1', port, product: 100, serviceId: 100 }
  fs.writeFileSync(path.join(environment.projectPath, 'network/connectionConfig.js'),
    "'use strict'\nmodule.exports = Object.freeze(" + JSON.stringify(settings) + ')')
  const simulator = new Simulator(config, reporter, new AbortController().signal)
  try {
    await simulator.connect(environment.projectPath)
    const mini = simulator.mini
    reporter.event('开始读取微信登录页')
    await until(async () => {
      const current = await mini.currentPage()
      return current && current.path === 'pages/auth/login/login' && current
    }, 'v3 WeChat login page', 30000)
    const read = () => mini.evaluate(() => {
      const current = getCurrentPages().slice(-1)[0]
      return { route: current.route, category: current.data.userCategory, level: current.data.vipLevel,
        account: current.data.account, error: current.data.loginError, submitting: current.data.submitting,
        alive: current.alive, mode: current.data.mode, channelsLoaded: current.data.channelsLoaded }
    })
    assert.equal((await read()).category, 'invalid')
    reporter.event('微信登录页初始非法身份已确认')
    await until(async () => (await read()).channelsLoaded, 'initial account channels loaded', 15000)
    // currentPage changes before the simulator finishes its native navigation
    // animation. Wait for that transition before invoking another page action.
    await new Promise(resolve => setTimeout(resolve, 600))
    // This tool version times out in Page.getElements. Invoke the page's real
    // input/submit handlers; never assign identity or mock any network result.
    await mini.evaluate((name, secret) => {
      const current = getCurrentPages().slice(-1)[0]
      current.onInput({ currentTarget: { dataset: { field: 'account' } }, detail: { value: name } })
      current.onInput({ currentTarget: { dataset: { field: 'password' } }, detail: { value: secret } })
      current.submit()
    }, login, password)
    await until(async () => {
      const state = await read()
      reporter.report.wechatLastLogin = state
      if (state.error && !state.submitting) {
        const error = new Error('WeChat v3 login failed: ' + state.error)
        error.fatal = true
        throw error
      }
      return state.route !== 'pages/auth/login/login'
    }, 'real v3 Wasm/TCP WeChat password login', 60000)
    reporter.event('微信真实密码登录已完成')
    await simulator.page('/pages/mine/mine', true)
    await until(async () => (await read()).category === 'normal', 'visible authoritative VIP0', 30000)
    const state = await read()
    assert.equal(state.level, 0)
    assert.equal(state.account.userId, userId)
    const rectangle = await until(async () => {
      const value = await mini.evaluate(() => new Promise(resolve => {
        wx.nextTick(() => wx.createSelectorQuery().select('.vip-level').boundingClientRect().exec(values => resolve(values[0])))
      }))
      reporter.report.wechatLastLayout = value
      return value && value.width > 0 && value.height > 0 && value
    }, 'WeChat finishes rendering the real VIP0 badge', 15000)
    // Video timing does not depend on the tool's optional screenshot endpoint.
    // Keep the visible-layout assertion; captureScreenshot can hang this IDE.
    if (config.captureScreenshots === true) await mini.screenshot({ path: path.join(reporter.directory, 'wechat-v3-vip0.png') })
    reporter.report.wechat = { pass: true, category: 'normal', vipLevel: 0, visible: true, rectangle,
      host: 'Official WeChat developer tools; production WXWebAssembly and wx.TCPSocket' }
    reporter.report.cases.push({ name: 'actual WeChat v3 initial invalid, password login, authoritative normal VIP0 renders', pass: true })
    if (vip) await require('./gatewayVipGui').gatewayVipGui(mini, reporter)
    if (!vip) {
    await mini.evaluate(() => getCurrentPages().slice(-1)[0].openAccountSecurity())
    await until(async () => {
      const current = await mini.currentPage()
      return current && current.path === 'pages/auth/login/login'
    }, 'visible account security entry', 15000)
    await until(async () => mini.evaluate(() => getCurrentPages().slice(-1)[0].data.channelsLoaded), 'real account channel query', 15000)
    const security = await mini.evaluate(() => {
      const page = getCurrentPages().slice(-1)[0]
      const result = { mode: page.data.mode, phoneDisplay: page.data.phoneDisplay, channels: page.data.channels }
      page.setMode({ currentTarget: { dataset: { mode: 'recover' } } })
      result.passwordVerified = page.data.passwordVerified
      return result
    })
    assert.equal(security.mode, 'security')
    assert.equal(security.phoneDisplay, '未绑定')
    assert.equal(security.passwordVerified, false)
    assert.deepEqual(security.channels, { sms: false, wechat: false, qq: false, math: true })
    reporter.report.cases.push({ name: 'actual WeChat account security, unbound phone, provider gating and separate verification step', pass: true })
    await new Promise(resolve => setTimeout(resolve, 600))
    const returned = await mini.navigateBack()
    reporter.report.wechatReturn = { path: returned && returned.path,
      stack: (await mini.pageStack()).map(page => page.path), evaluated: await read() }
    await until(async () => {
      const page = await mini.currentPage()
      return page && page.path === 'pages/mine/mine'
    }, 'return to account summary', 15000)
    reporter.save()
    }
    // The account case ends on its security page. Media suites require their
    // own navigation; do not add an unrelated switchTab to account acceptance.
    if (video || voice) await simulator.page('/pages/mine/mine', true)
    if (video) await require('./gatewayV3Video').gatewayV3Video(simulator, reporter, config.videoProbeOnly)
    if (voice) await require('./gatewayVoice').gatewayVoiceGui(simulator, reporter)
    const errors = reporter.report.runtimeDiagnostics || []
    const runtimeErrors = await mini.evaluate(() => wx.__cookAppErrors)
    assert.ok(Array.isArray(runtimeErrors), 'Runtime exception observation must be installed')
    reporter.report.wechat.runtimeErrors = runtimeErrors
    reporter.report.wechat.consoleCaptured = reporter.report.environment.consoleCaptured
    assert.equal(runtimeErrors.length, 0, 'Actual app errors or unhandled rejections occurred')
    reporter.report.wechat.errors = errors
    assert.equal(errors.length, 0, 'Official simulator emitted errors or warnings; inspect runtimeDiagnostics and report events')
  } catch (error) {
    if (simulator.mini) {
      try {
        reporter.report.wechatNavigation = await simulator.mini.evaluate(() => ({
          pages: getCurrentPages().map(page => page.route),
          recent: (wx.getStorageSync('cook_debug_logs') || []).slice(-35)
        }))
      } catch (_) {}
    }
    if (simulator.mini && config.captureScreenshots === true) {
      try { await simulator.mini.screenshot({ path: path.join(reporter.directory, 'wechat-v3-failure.png') }) } catch (_) {}
    }
    reporter.save()
    throw error
  } finally {
    try {
      if (simulator.mini) await simulator.mini.evaluate(() => getApp().__cookTest.gateway.disconnect())
    } catch (_) {}
    await simulator.disconnect()
  }
}

module.exports = { gatewayV3Gui }