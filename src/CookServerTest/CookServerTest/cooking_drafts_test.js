'use strict'
const fs = require('node:fs')
const path = require('node:path')
const assert = require('node:assert/strict')
const crypto = require('node:crypto')
const { loadConfig } = require('../../CookWxTest/lib/config')
const { TestEnvironment } = require('../../CookWxTest/lib/environment')
const { TestHttpClient } = require('../../CookWxTest/lib/http')
const { until } = require('../../CookWxTest/lib/wait')

// The complete draft/review and cooking contract against the real native
// server, isolated MySQL and Redis. No production account/data is modified.
async function main() {
  const options = Object.fromEntries(process.argv.slice(2).map(arg => { const i = arg.indexOf('='); assert.ok(i > 0); return [arg.slice(0, i), arg.slice(i + 1)] }))
  assert.deepEqual(Object.keys(options).sort(), ['--bin', '--output'])
  const output = path.resolve(options['--output'])
  assert.ok(!fs.existsSync(output)); fs.mkdirSync(output, { recursive: true })
  const report = { pass: false, cases: [], boundary: 'Native CookServer/CookHttpServer and isolated MySQL/Redis; no phone GUI claim' }
  const reporter = { runId: 'cooking-drafts-' + Date.now() + '-' + process.pid, directory: output, report,
    event: value => console.log(value), save: () => fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify(report, null, 2)) }
  const stop = path.join(output, 'cook.stop')
  const config = { ...loadConfig(), serverRoot: path.resolve(options['--bin']), voiceProvider: 'disabled', uniqueProject: true,
    serverArguments: ['--http-only', '--stop-file=' + stop, '--run-for-ms=300000'] }
  const env = new TestEnvironment(config, reporter, new AbortController().signal)
  const http = new TestHttpClient(config.serverPort)
  const record = name => { report.cases.push({ name, pass: true }); reporter.save(); console.log('PASS ' + name) }
  try {
    env.prepare()
    const ini = path.join(env.serverPath, 'CookServer.ini')
    fs.appendFileSync(ini, '\r\n[VideoOptimize]\r\nEnabled=false\r\n')
    await env.startBackend()
    const owner = await http.json('/api/auth/register', { body: { account: reporter.runId, password: crypto.randomBytes(12).toString('hex'), nickname: 'Draft owner' } })
    const peer = await http.json('/api/auth/register', { body: { account: reporter.runId + 'p', password: crypto.randomBytes(12).toString('hex'), nickname: 'Peer' } })
    const admin = await http.json('/api/auth/login', { body: { account: 'qmzdc', password: 'yangnan' } })
    const call = (url, body, token = owner.token) => http.json(url, { token, body })
    const fail = async (url, body, token = owner.token) => { const value = await http.request(url, { token, body }); assert.ok(value.status !== 200 || value.json.ok === false, JSON.stringify(value.json)); return value.json }
    let nonce = 0
    const step = (id, active, durationSeconds, stoveStarts = [], stoveEnds = [], preparationSeconds = active ? 0 : 5) => ({
      id, title: id, detail: 'Full operation ' + id, active, durationSeconds, stoveStarts, stoveEnds, preparationSeconds,
      canPause: active, continuesDuringPause: !active, safetyLevel: 'normal', backgroundWaitMode: 'watch' })
    const draft = async (tasks, priceType = 'coin') => (await call('/api/recipes/custom/save', { recipe: {
      schemaVersion: '1.0', id: 'nonce_' + (++nonce), title: 'Draft ' + nonce, category: 'vegetable', priceType, priceAmount: priceType === 'free' ? 0 : 7,
      ingredients: [{ name: 'Potato', amount: '100克' }], tasks } })).recipe
    const save = (recipe, changes = {}) => call('/api/recipes/creation/save', { recipeId: recipe.id, currentRevisionId: recipe.currentRevisionId,
      editorVersion: 2, steps: recipe.tasks, priceType: recipe.priceType, priceAmount: recipe.priceAmount, ...changes })
    const submit = recipe => call('/api/recipes/creation/submit', { recipeId: recipe.id, currentRevisionId: recipe.currentRevisionId })
    const decide = (recipe, decision) => call('/api/recipes/reviews/decide', { reviewId: recipe.reviewId, decision, reason: 'Test decision' }, admin.token)
    const history = recipe => call('/api/recipes/reviews/detail?recipeId=' + encodeURIComponent(recipe.id), undefined, admin.token)

    let recipe = await draft([step('cut', true, 10), step('boil', false, 20, [1], [1])])
    assert.equal(recipe.status, 'draft'); assert.equal(recipe.canSubmit, true); assert.ok(!recipe.reviewId)
    await fail('/api/recipes/creation/detail?recipeId=' + recipe.id, undefined, peer.token)
    await fail('/api/recipes/reviews/detail?recipeId=' + recipe.id)
    record('Saving a new paid draft creates no review and does not grant other users access')
    const firstDraftRevision = recipe.currentRevisionId
    recipe = (await save(recipe)).recipe
    assert.equal(recipe.currentRevisionId, firstDraftRevision)
    recipe = (await save(recipe, { steps: recipe.tasks.map((task, i) => ({ ...task, durationSeconds: i ? 20 : 12 })) })).recipe
    assert.notEqual(recipe.currentRevisionId, firstDraftRevision); assert.equal(recipe.status, 'draft'); assert.ok(!recipe.reviewId)
    assert.equal(recipe.tasks[0].voiceText, 'cut。Full operation cut')
    record('Changed Save only persists draft, no-op Save retains its revision and full narration text')
    recipe = (await submit(recipe)).recipe
    assert.equal(recipe.reviewState, 'pending'); assert.equal(recipe.canSubmit, false); assert.equal(recipe.reviewNumber, 1)
    const submitted = JSON.parse(JSON.stringify(recipe))
    const repeated = (await submit(recipe)).recipe
    assert.equal(repeated.reviewId, recipe.reviewId); assert.equal(repeated.changesRemaining, recipe.changesRemaining)
    assert.equal((await save(recipe)).recipe.canSubmit, false)
    record('Explicit submission becomes pending; duplicate submission and no-op Save do not enable or consume quota')
    recipe = (await save(recipe, { priceAmount: 9, steps: recipe.tasks.map((task, i) => ({ ...task, detail: i ? task.detail : 'Privately changed detail' })) })).recipe
    assert.equal(recipe.canSubmit, true); assert.equal(recipe.reviewId, submitted.reviewId)
    const old = await history(recipe)
    assert.equal(old.recipe.priceAmount, 7); assert.equal(old.recipe.tasks[0].detail, 'Full operation cut')
    await decide(submitted, 'approved')
    const preserved = (await call('/api/recipes/creation/detail?recipeId=' + recipe.id)).recipe
    assert.equal(preserved.priceAmount, 9); assert.equal(preserved.tasks[0].detail, 'Privately changed detail'); assert.equal(preserved.canSubmit, true)
    record('Pending immutable review retains submitted content while author saves edits; decision preserves newer private draft')
    await fail('/api/recipes/creation/submit', { recipeId: recipe.id, currentRevisionId: firstDraftRevision })
    await fail('/api/recipes/creation/submit', { recipeId: recipe.id, currentRevisionId: recipe.currentRevisionId }, peer.token)
    recipe = (await submit(recipe)).recipe
    assert.equal(recipe.reviewNumber, 2); assert.equal(recipe.canSubmit, false)
    const second = await history(recipe)
    assert.equal(second.history.length, 2); assert.equal(second.previousApprovedRecipe.priceAmount, 7); assert.equal(second.recipe.priceAmount, 9)
    record('Owner and draft-version guards reject stale submissions; changed draft submits a new differential review')
    const noOpRevision = recipe.currentRevisionId
    assert.equal((await save(recipe)).recipe.currentRevisionId, noOpRevision)
    record('Saving submitted content without changes leaves submit disabled')

    const free = await draft([step('first', true, 10), step('latewait', false, 30, [1], []), step('finish', true, 8, [2], [1, 2])], 'free')
    assert.equal(free.status, 'draft'); assert.equal(free.canSubmit, true)
    const a = (await submit(free)).recipe
    assert.equal(a.status, 'published'); assert.equal(a.canSubmit, false)
    const b = (await submit(await draft([step('start', true, 7, [2], []), step('wait', false, 20), step('end', true, 6, [1], [1, 2])], 'free'))).recipe
    const c = (await submit(await draft([step('wash', true, 9), step('chop', true, 8)], 'free'))).recipe
    record('Free draft is private until explicit submission, then publishes without paid review')
    const plan = await call('/api/plan/start', { recipeIds: [a.id, b.id, c.id], stoveCount: 2, lite: true })
    assert.equal(plan.stoveCount, 2); assert.equal(plan.schedulingVersion, 2)
    const timeline = plan.timeline
    for (const r of [a, b, c]) {
      let previousEnd = 0
      for (const original of r.tasks) {
        const stages = timeline.filter(task => task.sourceTaskId === original.id).sort((x, y) => x.startSeconds - y.startSeconds)
        assert.equal(stages.length, original.active ? 1 : 2)
        assert.ok(stages[0].startSeconds >= previousEnd)
        if (!original.active) { assert.equal(stages[0].phase, 'prepare'); assert.ok(stages[0].active); assert.equal(stages[0].durationSeconds, 5); assert.equal(stages[1].phase, 'wait'); assert.ok(stages[1].startSeconds >= stages[0].endSeconds) }
        previousEnd = stages.at(-1).endSeconds
      }
    }
    const active = timeline.filter(task => task.active).sort((x, y) => x.startSeconds - y.startSeconds)
    for (let i = 1; i < active.length; i++) assert.ok(active[i].startSeconds >= active[i - 1].endSeconds)
    assert.ok(timeline.some(wait => !wait.active && active.some(task => task.recipeId !== wait.recipeId && task.startSeconds < wait.endSeconds && task.endSeconds > wait.startSeconds)))
    record('Strict per-dish order, separate >=5 second foreground preparation, global foreground serialization and background interleaving')
    const events = timeline.flatMap(task => [{ time: task.startSeconds, type: 1, task }, { time: task.endSeconds, type: 0, task }]).sort((x, y) => x.time - y.time || x.type - y.type)
    const holders = new Map()
    for (const event of events) {
      for (const stove of event.type ? event.task.stoveStarts : event.task.stoveEnds) {
        if (event.type) { assert.ok(!holders.has(stove) || holders.get(stove) === event.task.recipeId); holders.set(stove, event.task.recipeId) }
        else { assert.equal(holders.get(stove), event.task.recipeId); holders.delete(stove) }
      }
    }
    assert.equal(holders.size, 0)
    assert.ok(timeline.some(task => task.dependencies.some(id => timeline.find(parent => parent.id === id && parent.recipeId !== task.recipeId))))
    record('Physical multi-stove ownership is exclusive across steps, crosses recipes via release dependencies and avoids circular acquisition deadlock')
    for (const value of [0, 9, -1, 1.5, '2', null]) await fail('/api/plan/start', { recipeIds: [a.id], stoveCount: value })
    await fail('/api/plan/start', { recipeIds: [a.id], stoveCount: 1 })
    for (const patch of [{ preparationSeconds: 4 }, { preparationSeconds: 5.5 }, { stoveStarts: [9] }, { stoveStarts: [1, 1] }, { stoveEnds: [1] }]) {
      const bad = step('bad', false, 10); Object.assign(bad, patch)
      await fail('/api/recipes/custom/save', { recipe: { schemaVersion: '1.0', id: 'bad_' + (++nonce), title: 'Bad', category: 'vegetable', ingredients: [{ name: 'Potato', amount: '10克' }], tasks: [bad] } })
    }
    record('Typed stove-count boundaries, unavailable burners, minimum preparation, duplicates and unmatched release are rejected')
    const lastStove = (await submit(await draft([step('eighth', true, 5, [8], [8])], 'free'))).recipe
    assert.equal(lastStove.estimatedSeconds, 5)
    assert.equal((await call('/api/plan/start', { recipeIds: [lastStove.id], stoveCount: 8 })).summary.totalSeconds, 5)
    await fail('/api/plan/start', { recipeIds: [lastStove.id], stoveCount: 7 })
    record('Stove eight works at the upper bound and single-dish estimates are independent of the default two-stove plan')
    const responses = await Promise.all(Array.from({ length: 48 }, () => call('/api/plan/preview', { recipeIds: [a.id, b.id, c.id], stoveCount: 2, summaryOnly: true })))
    assert.ok(responses.every(value => value.ok && value.stoveCount === 2 && value.summary.totalSeconds > 0))
    record('48 concurrent real plan previews complete with consistent physical-resource settings')
    const background = a.tasks.find(task => !task.active)
    await call('/api/recipes/personalization/save', { recipeId: a.id, taskOrder: a.tasks.map(task => task.id),
      stepSettingsOverrides: [{ taskId: background.id, preparationSeconds: 9, stoveStarts: [1], stoveEnds: [] }], durationOverrides: [{ taskId: background.id, durationSeconds: 23 }] })
    let personalized = await call('/api/plan/start', { recipeIds: [a.id], stoveCount: 2 })
    assert.equal(personalized.timeline.find(task => task.sourceTaskId === background.id && task.phase === 'prepare').durationSeconds, 9)
    const actual = await call('/api/recipes/personalization/sync-times', { items: [{ recipeId: a.id, durationOverrides: [
      { taskId: background.id + '~prepare', durationSeconds: 8 }, { taskId: background.id, durationSeconds: 17 } ] }] })
    assert.equal(actual.updatedTaskCount, 2)
    personalized = await call('/api/plan/start', { recipeIds: [a.id], stoveCount: 2 })
    assert.equal(personalized.timeline.find(task => task.sourceTaskId === background.id && task.phase === 'prepare').durationSeconds, 8)
    assert.equal(personalized.timeline.find(task => task.sourceTaskId === background.id && task.phase === 'wait').durationSeconds, 17)
    record('Personalized preparation and background time persist separately and actual-time synchronization retains physical stove configuration')
    let modeRecipe = b
    for (const active of [true, false]) {
      modeRecipe = (await save(modeRecipe, { steps: modeRecipe.tasks.map(task => task.shortId === 'wait' ? { ...task, active, preparationSeconds: active ? 0 : 5 } : task) })).recipe
      modeRecipe = (await submit(modeRecipe)).recipe
    }
    assert.equal((await history(modeRecipe)).history.length, 3)
    record('Foreground/background changes produce replayable differential history across both directions')
    recipe = (await save(recipe, { steps: recipe.tasks.map((task, i) => i ? task : { ...task, title: '翻炒', detail: '小火翻炒，炒至变色😀' }) })).recipe
    assert.equal(recipe.tasks[0].voiceText, '翻炒。小火翻炒，炒至变色😀')
    const privateRevision = recipe.currentRevisionId, iniBytes = fs.readFileSync(ini)
    const server = env.children.find(item => item.name === 'cook-server').child
    fs.writeFileSync(stop, '')
    await env.completed(server, 30000)
    const restarted = env.spawn('cook-restart', env.serverExecutablePath, ['--http-only', '--stop-file=' + path.join(output, 'restart.stop'), '--run-for-ms=60000'])
    await until(async () => { if (restarted.exitCode != null) throw new Error('Restart failed'); try { return (await http.json('/api/health')).ok } catch (_) { return false } }, 'native restart', 30000)
    const restoredDraft = (await call('/api/recipes/creation/detail?recipeId=' + recipe.id)).recipe
    assert.equal(restoredDraft.currentRevisionId, privateRevision); assert.equal(restoredDraft.canSubmit, true)
    assert.equal(restoredDraft.tasks[0].voiceText, '翻炒。小火翻炒，炒至变色😀')
    const restoredPlan = await call('/api/plan/start', { recipeIds: [a.id], stoveCount: 2 })
    assert.equal(restoredPlan.timeline.find(task => task.sourceTaskId === background.id && task.phase === 'prepare').durationSeconds, 8)
    assert.equal((await history(recipe)).history.length, 2)
    const restoredMode = (await call('/api/recipes/creation/detail?recipeId=' + modeRecipe.id)).recipe
    assert.equal(restoredMode.tasks.find(task => task.shortId === 'wait').active, false)
    assert.equal((await history(modeRecipe)).history.length, 3)
    assert.ok(fs.readFileSync(ini).equals(iniBytes))
    record('Graceful restart restores private draft, immutable review history, separate personalized durations and Chinese/emoji narration without INI data writes')
    report.pass = true; reporter.save()
  } finally { await env.stop(); reporter.save() }
}
main().catch(error => { console.error(error.stack); process.exitCode = 1 })