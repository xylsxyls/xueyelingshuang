const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const A = require('../lib/wasmProject').load('cache/AccountProtocol')

function pageFor(api) {
  let definition
  const calls = []
  const wx = { switchTab: value => calls.push(['navigate', value.url]), showToast() {}, showModal() {} }
  const gateway = { subscribe(callback) { callback({ userCategory: 'invalid', userCategoryText: '非法用户', phoneDisplay: '未绑定' }); return () => {} } }
  vm.runInNewContext(fs.readFileSync(path.join(__dirname, '../../CookWx/pages/auth/login/login.js'), 'utf8'), {
    Page(value) { definition = value }, wx,
    require(name) { if (name.endsWith('/api')) return api; if (name.endsWith('/AccountProtocol')) return A;
      if (name.endsWith('/accountErrors')) return require('../lib/wasmProject').load('utils/accountErrors'); return gateway }
  })
  const page = Object.assign({}, definition, { data: JSON.parse(JSON.stringify(definition.data)), setData(value) { Object.assign(this.data, value) } })
  page.onLoad({}); page.alive = true
  return { page, calls }
}

test('late cancelled channel query cannot overwrite a newer login', async () => {
  let rejectChannels
  const api = { accountChannels: () => new Promise((resolve, reject) => { rejectChannels = reject }), login: async () => ({ ok: true }) }
  const { page, calls } = pageFor(api)
  page.onShow()
  page.setData({ account: 'user1', password: 'password1' })
  await page.submit()
  rejectChannels(Object.assign(new Error('cancelled old read'), { accountResult: A.ACCOUNT_CANCELLED }))
  await new Promise(resolve => setImmediate(resolve))
  assert.equal(page.data.loginError, '')
  assert.equal(calls[0][0], 'navigate')
})

test('password form requires separate verified SMS and retry clears a consumed proof', async () => {
  const invoked = []
  const api = {
    sendAccountSms: async (phone, purpose) => { invoked.push(['sms', phone, purpose]); return { challenge: 'one-time' } },
    verifyPasswordSms: async (challenge, code) => { invoked.push(['verify', challenge, code]); return { verified: true } },
    resetPassword: async password => { invoked.push(['reset', password]); throw Object.assign(new Error('expired'), { accountResult: 2 }) }
  }
  const { page } = pageFor(api)
  page.setData({ mode: 'recover', phone: '13800000000', channels: { sms: true }, newPassword: 'new-password', confirmPassword: 'new-password' })
  await page.savePassword()
  assert.equal(invoked.length, 0)
  await page.sendCode()
  assert.equal(invoked[0][2], A.ACCOUNT_SMS_RESET_PASSWORD)
  page.setData({ code: '123456' })
  await page.submitCode()
  assert.equal(page.data.passwordVerified, true)
  assert.equal(page.data.code, '')
  page.setData({ newPassword: 'new-password', confirmPassword: 'new-password' })
  await page.savePassword()
  assert.equal(invoked[2][0], 'reset')
  assert.equal(page.data.passwordVerified, false)
  assert.equal(page.data.challenge, '')
  assert.equal(page.data.newPassword, '')
})

test('disabled provider is never invoked; phone edits and hiding clear old challenge and secrets', async () => {
  let requested = false
  const { page } = pageFor({ sendAccountSms: async () => { requested = true } })
  page.setData({ mode: 'sms', phone: '13800000000', password: 'secret', code: '123456', challenge: 'old' })
  await page.sendCode()
  assert.equal(requested, false)
  page.onInput({ currentTarget: { dataset: { field: 'phone' } }, detail: { value: '13900000000' } })
  assert.equal(page.data.challenge, '')
  page.onHide()
  assert.equal(page.data.password, '')
  assert.equal(page.data.code, '')
  assert.equal(page.alive, false)
})