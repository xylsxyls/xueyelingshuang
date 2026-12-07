const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')

function fixture(gender = 'female') {
  let selected = gender
  const pending = []
  const toasts = []
  const module = { exports: {} }
  const voice = { getGender: () => selected, setGender: value => { selected = value },
    genderLabel: value => value === 'male' ? '男声' : '女声' }
  const context = { module, wx: { showToast: value => toasts.push(value.title) }, require: name => ({
    './api': { voiceCapabilities: () => new Promise((resolve, reject) => pending.push({ resolve, reject })) },
    './voice': voice
  })[name] }
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, '../../CookWx/utils/voiceOptions.js'), 'utf8'), context)
  const page = { data: {}, setData(value) { Object.assign(this.data, value) } }
  return { options: module.exports, page, pending, toasts, gender: () => selected }
}

test('unavailable Kangkang disables male and explains switching an old male preference to female', async () => {
  const f = fixture('male')
  const work = f.options.refresh(f.page)
  assert.equal(f.options.canSelect(f.page, 'male'), false)
  f.pending[0].resolve({ ok: true, maleAvailable: false })
  await work
  assert.equal(f.page.data.maleVoiceAvailable, false)
  assert.equal(f.gender(), 'female')
  assert.equal(f.page.data.voiceGender, 'female')
  assert.ok(f.toasts.some(value => value.includes('已选择女声')))
})

test('available Kangkang preserves the selection and permits male only after the actual reply', async () => {
  const f = fixture('male')
  const work = f.options.refresh(f.page)
  assert.equal(f.options.canSelect(f.page, 'male'), false)
  f.pending[0].resolve({ ok: true, maleAvailable: true })
  await work
  assert.equal(f.options.canSelect(f.page, 'male'), true)
  assert.equal(f.gender(), 'male')
})

test('network failure keeps the preference and marks capability unknown without enabling male', async () => {
  const f = fixture('male')
  const work = f.options.refresh(f.page)
  f.pending[0].reject(new Error('connection lost'))
  await work
  assert.equal(f.gender(), 'male')
  assert.equal(f.options.canSelect(f.page, 'male'), false)
  assert.equal(f.page.data.maleVoiceStatus, '状态获取失败')
  assert.equal(f.options.canSelect(f.page, 'female'), true)
})

test('hidden-page capability replies cannot change the stored preference', async () => {
  const f = fixture('male')
  const work = f.options.refresh(f.page)
  f.options.cancel(f.page)
  f.pending[0].resolve({ ok: true, maleAvailable: false })
  await work
  assert.equal(f.gender(), 'male')
})

test('an older unavailable reply cannot overwrite a newer available result', async () => {
  const f = fixture('male')
  const first = f.options.refresh(f.page)
  const second = f.options.refresh(f.page)
  f.pending[1].resolve({ ok: true, maleAvailable: true })
  await second
  f.pending[0].resolve({ ok: true, maleAvailable: false })
  await first
  assert.equal(f.page.data.maleVoiceAvailable, true)
  assert.equal(f.gender(), 'male')
})
