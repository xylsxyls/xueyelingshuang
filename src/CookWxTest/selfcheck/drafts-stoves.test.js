'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs'), path = require('node:path'), vm = require('node:vm')
const settings = require('../lib/wasmProject').load('utils/stepSettings')
const flow = require('../lib/wasmProject').load('utils/personalizationFlow')
const voice = require('../lib/wasmProject').load('utils/cookVoiceText')
const runtime = require('../lib/wasmProject').load('pages/cook/planRuntime')
const sync = require('../lib/wasmProject').load('utils/cookPersonalizationSync')
const assets = require('../lib/wasmProject').load('utils/creationAssets')
const { fixture } = require('./fixtures/cookPage')
const flush = () => new Promise(resolve => setImmediate(resolve))

test('后台准备至少5秒，保留物理多灶台编号，旧stove资源兼容单步占用', () => {
  assert.deepEqual(settings.normalize({ active: false, resource: 'stove' }), { preparationSeconds: 5, stoveStarts: [1], stoveEnds: [1] })
  assert.deepEqual(settings.payload({ active: false, preparationSeconds: 8, stoveStarts: [2, 1], stoveEnds: [2] }), { preparationSeconds: 8, stoveStarts: [1, 2], stoveEnds: [2] })
  for (const duration of [0, 4, 5.5, 86401, NaN]) assert.throws(() => settings.payload({ active: false, preparationSeconds: duration }))
  assert.equal(settings.payload({ active: true, preparationSeconds: 3 }).preparationSeconds, 0)
})
test('个性化准备和多灶台修改保存重开后保留，原作者时间仍可见', () => {
  const base = { id: 'r', tasks: [{ id: 'r.b', shortId: 'b', title: '焯水', active: false, durationSeconds: 20, preparationSeconds: 5, stoveStarts: [1], stoveEnds: [1] }] }
  const steps = flow.merge(base, {}, String)
  steps[0].preparationSeconds = 12; steps[0].stoveStarts = [1, 2]; steps[0].stoveEnds = [1, 2]
  const body = flow.payload('r', steps)
  assert.equal(body.stepSettingsOverrides.length, 1)
  const reopened = flow.merge(base, body, String)
  assert.equal(reopened[0].preparationSeconds, 12); assert.equal(reopened[0].originalPreparationSeconds, 5)
  assert.deepEqual(reopened[0].stoveStarts, [1, 2]); assert.deepEqual(body.durationOverrides, [])
})
test('完整操作分段不截断且低于TTS字节和字符上限，后台等待不重复准备操作', () => {
  const task = { title: '焯水', detail: ('😀小火等沸腾。ABC').repeat(160) }
  const chunks = voice.buildTaskVoiceTexts(task)
  assert.ok(chunks.length > 3)
  assert.equal(chunks.join(''), voice.buildTaskVoiceText(task))
  assert.ok(chunks.every(text => Buffer.byteLength(text) <= 1200 && text.length <= 450))
  assert.deepEqual(voice.buildTaskVoiceTexts({ ...task, phase: 'wait' }), [])
  assert.equal(voice.buildTaskVoiceTexts({ ...task, phase: 'prepare' }).join(''), chunks.join(''))
  const emoji = { title: '操作', detail: '😀'.repeat(800) }
  const emojiChunks = voice.buildTaskVoiceTexts(emoji)
  assert.equal(emojiChunks.join(''), voice.buildTaskVoiceText(emoji))
  assert.ok(emojiChunks.every(text => text.length <= 400 && Buffer.byteLength(text) <= 1200))
})
test('后台准备实际时间同步到原步骤准备字段，不与后台时长混淆，最少保存5秒', () => {
  const timeline = [{ id: 'r.b~prepare', sourceTaskId: 'r.b', recipeId: 'r', phase: 'prepare', startSeconds: 0, endSeconds: 3, durationSeconds: 3, active: true },
    { id: 'r.b', sourceTaskId: 'r.b', recipeId: 'r', phase: 'wait', startSeconds: 3, endSeconds: 23, durationSeconds: 20, active: false }]
  const clock = runtime.create({ timeline, summary: { totalSeconds: 23 } }); runtime.tick(clock, 23)
  assert.deepEqual(sync.buildItems(clock), [{ recipeId: 'r', durationOverrides: [{ taskId: 'r.b~prepare', durationSeconds: 5 }, { taskId: 'r.b', durationSeconds: 20 }] }])
})
test('跨步骤灶台释放依赖在加10秒、提前完成和跳过之后仍然约束下一道菜', () => {
  const make = () => runtime.create({ summary: { totalSeconds: 30 }, timeline: [
    { id: 'a.start', recipeId: 'a', active: true, startSeconds: 0, endSeconds: 5, durationSeconds: 5, stoveStarts: [1], stoveEnds: [] },
    { id: 'a.wait', recipeId: 'a', active: false, taskMode: 'background', startSeconds: 5, endSeconds: 25, durationSeconds: 20, dependencies: ['a.start'], stoveStarts: [], stoveEnds: [1] },
    { id: 'b.start', recipeId: 'b', active: true, startSeconds: 25, endSeconds: 30, durationSeconds: 5, dependencies: ['a.wait'], stoveStarts: [1], stoveEnds: [1] }
  ] })
  const clock = make(); runtime.tick(clock, 5); runtime.addTime(clock, 'a.wait', 10)
  const wait = clock.timeline.find(task => task.id === 'a.wait'), next = clock.timeline.find(task => task.id === 'b.start')
  assert.equal(wait.endSeconds, 35); assert.ok(next.startSeconds >= wait.endSeconds)
  runtime.skipTask(clock, 'a.wait'); assert.ok(next.startSeconds >= wait.endSeconds)
  const early = make(); runtime.tick(early, 2); runtime.finishTask(early, 'a.start')
  assert.ok(early.timeline.find(task => task.id === 'b.start').startSeconds >= early.timeline.find(task => task.id === 'a.wait').endSeconds)
})
test('改变灶台数量会重算预览，旧数量的晚到响应不能覆盖新选择', async () => {
  const f = fixture('plan'), requests = []
  f.api.previewPlan = (ids, options) => new Promise(resolve => requests.push({ options, resolve }))
  f.page.onStoveCount({ detail: { value: 2 } })
  assert.equal(f.page.data.stoveCount, 3); assert.equal(requests[0].options.data.stoveCount, 3)
  f.page.onStoveCount({ detail: { value: 1 } })
  assert.equal(requests[0].options.isStale(), true)
  requests[0].resolve({ ok: true, stoveCount: 3, summary: { totalSeconds: 300 }, timeSegments: [], freeBlocks: [] }); await flush()
  assert.equal(f.page.data.stoveCount, 2); assert.equal(f.page.data.plan, null)
  requests[1].resolve({ ok: true, stoveCount: 2, summary: { totalSeconds: 120 }, timeSegments: [], freeBlocks: [] }); await flush()
  assert.equal(f.page.data.plan.summary.totalSeconds, 120)
})
test('创作列表只依据服务端canSubmit显示可提交与审核中', () => {
  const rows = assets.build([{ id: 'r', authorUserId: 'u', canSubmit: false, reviewState: 'pending', currentRevisionId: 'r1' },
    { id: 's', authorUserId: 'u', canSubmit: true, status: 'draft', reviewState: 'pending', currentRevisionId: 's1' }], [], 'u', recipe => ({ id: recipe.id, recipeId: recipe.id }))
  assert.equal(rows[0].submitLabel, '审核中'); assert.equal(rows[0].canSubmit, false)
  assert.equal(rows[1].submitLabel, '提交审核'); assert.equal(rows[1].privateMedia, true)
})
test('用户主动重新播报不被上一条长说明阻塞，自动休息仍等待完整操作', async () => {
  const f = fixture('cook')
  f.page.toggleRunning(); await flush()
  f.calls.enable.forEach(operation => { if (operation.success) operation.success({ errMsg: 'ok' }); if (operation.complete) operation.complete({ errMsg: 'ok' }) })
  f.page.instructionSpeech = new Promise(() => {})
  const before = f.calls.speaks.length
  f.page.remindCurrent(true); await flush()
  assert.ok(f.calls.speaks.slice(before).includes('stop'))
  assert.ok(f.calls.speaks.slice(before).includes('sequence'))
  f.page.onUnload()
  f.calls.disable.forEach(operation => { if (operation.success) operation.success({ errMsg: 'ok' }); if (operation.complete) operation.complete({ errMsg: 'ok' }) })
})
test('列表提交期间连续点击只发一次，真实成功后刷新列表，换账号后不应用旧结果', async () => {
  let page, complete, submissions = 0, loads = 0
  const app = { globalData: { userId: 'u' } }, calls = []
  const api = { submitSavedCreation: () => { submissions++; return new Promise(resolve => { complete = resolve }) }, isStaleError: () => false }
  const file = path.resolve(__dirname, '../../CookWx/pages/mine/mine.js')
  vm.runInNewContext(fs.readFileSync(file, 'utf8'), { Page: value => { page = value }, getApp: () => app, wx: { showToast: value => calls.push(value) },
    require: name => name.endsWith('/api') ? api : require(path.resolve(path.dirname(file), name)), console, setTimeout, clearTimeout })
  page.data = { activeAssetTab: 'created', assetItems: [{ recipeId: 'r', currentRevisionId: 'draft1', canSubmit: true }] }
  page.setData = values => Object.assign(page.data, values); page.load = () => loads++; page.pageActive = true
  const event = { currentTarget: { dataset: { index: 0 } } }
  const pending = page.submitCreation(event); await page.submitCreation(event); assert.equal(submissions, 1)
  complete({ ok: true, recipe: { id: 'r', canSubmit: false } }); await pending
  assert.equal(loads, 1); assert.equal(page.data.submittingCreation, '')
  const old = page.submitCreation(event); app.globalData.userId = 'peer'; complete({ ok: true, recipe: { id: 'r' } }); await old
  assert.equal(loads, 1); assert.equal(app.globalData.recipeStateVersion, 1)
})