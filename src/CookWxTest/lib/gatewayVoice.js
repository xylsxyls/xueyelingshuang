'use strict'

const fs = require('node:fs')
const path = require('node:path')
const assert = require('node:assert/strict')
const http = require('node:http')
const https = require('node:https')
const { performance } = require('node:perf_hooks')

// Execute the production API and voice modules. Only wx callback/storage hosts
// are adapted to Node; all business replies and audio come from real services.
async function gatewayVoice(client, reporter) {
  const config = require('../lib/wasmProject').load('utils/config')
  assert.equal(config.NETWORK_TRANSPORT, 'gateway')
  assert.equal(config.VOICE_PREFETCH_DOWNLOAD_AUDIO, false)
  const events = []
  const downloads = []
  let failOneDownload = false
  const storage = new Map()
  const app = { globalData: { account: client.snapshot() } }
  const debugLog = Object.fromEntries(['info', 'warn', 'error'].map(level => [level,
    (scope, event, details) => events.push({ level, scope, event, details })]))
  const wxHost = {
    getStorageSync: key => storage.get(key),
    setStorageSync: (key, value) => storage.set(key, value),
    removeStorageSync: key => storage.delete(key),
    request() { throw new Error('Voice attempted HTTP instead of the gateway') },
    downloadFile(options) {
      assert.match(options.url, /^https?:\/\/.+\/audio\/[0-9a-f]{64}\.(wav|mp3)$/)
      const began = performance.now()
      if (failOneDownload) {
        failOneDownload = false
        reporter.event('Controlled fault: interrupt one audio GET before retry; this is an injected transport failure')
        queueMicrotask(() => { options.fail({ errMsg: 'controlled socket hang up' }); options.complete() })
        return { abort() {} }
      }
      const target = path.join(reporter.directory, 'voice-' + downloads.length + '.wav')
      const transport = options.url.startsWith('https:') ? https : http
      const request = transport.get(options.url, response => {
        const chunks = []
        let firstByte
        response.on('data', bytes => { if (firstByte === undefined) firstByte = performance.now() - began; chunks.push(bytes) })
        response.once('end', () => {
          const bytes = Buffer.concat(chunks)
          fs.writeFileSync(target, bytes)
          downloads.push(target)
          events.push({ scope: 'HTTP_AUDIO', event: 'DOWNLOAD', details: {
            firstByteMilliseconds: firstByte, milliseconds: performance.now() - began, bytes: bytes.length } })
          const result = { statusCode: response.statusCode, tempFilePath: target }
          options.success(result)
          options.complete(result)
        })
        response.once('error', error => { const result = { errMsg: error.message }; options.fail(result); options.complete(result) })
      })
      request.setTimeout(options.timeout || 30000, () => request.destroy(new Error('Audio HTTP timeout')))
      request.once('error', error => { const result = { errMsg: error.message }; options.fail(result); options.complete(result) })
      return { abort: () => request.destroy(new Error('Audio HTTP canceled')) }
    },
    reLaunch() { throw new Error('Authoritative gateway session unexpectedly disappeared') }
  }
  const gateway = {
    hasSession: () => client.snapshot().userCategory !== 'invalid',
    scopeMarker: () => client.snapshot().sessionMarker,
    request(options) {
      client.request(options).then(result => options.success(result),
        error => options.fail({ errMsg: error.message }))
      return { abort() {} }
    },
    downloadFile(options) {
      const promise = client.files.download(options)
      promise.then(result => { downloads.push(result.filePath); options.success(result); options.complete(result) },
        error => { const result = { errMsg: error.message }; options.fail(result); options.complete(result) })
      return { abort: () => promise.abort() }
    }
  }
  const load = (name, overrides) => {
    const filename = path.resolve(__dirname, '../../CookWx/utils', name + '.js')
    const module = { exports: {} }
    const source = fs.readFileSync(filename, 'utf8')
    const requireDependency = dependency => {
      assert.ok(Object.hasOwn(overrides, dependency), 'Unexpected production dependency: ' + dependency)
      return overrides[dependency]
    }
    new Function('require', 'module', 'exports', 'wx', 'getApp', source + '\n//# sourceURL=' + filename)(
      requireDependency, module, module.exports, wxHost, () => app)
    return module.exports
  }
  const api = load('api', { './config': config, './debugLog': debugLog, './cookGateway': gateway })
  const voice = load('voice', { './config': config, './debugLog': debugLog, './api': api, './cookGateway': gateway })
  try {
    const capabilities = await api.voiceCapabilities()
    assert.equal(capabilities.ok, true)
    assert.equal(capabilities.maleVoice, 'Kangkang')
    assert.equal(typeof capabilities.maleAvailable, 'boolean')
    for (const gender of ['male', 'female']) {
      const began = performance.now()
      const text = require('../lib/wasmProject').load('utils/cookVoiceText').buildTaskVoiceTexts({ title: '清洗切菜',
        detail: '请清洗蔬菜，切成均匀小块，擦干水分后再把锅烧热。' })[0]
      assert.ok(text.includes('切成均匀小块'), 'Narration must contain the actual operation detail')
      if (gender === 'male' && !capabilities.maleAvailable) {
        for (const unavailableGender of ['male', 'MALE']) {
          const unavailable = await api.voiceTts(text, unavailableGender)
          assert.equal(unavailable.ok, false)
          assert.equal(unavailable.errorCode, 'VOICE_UNAVAILABLE')
          assert.equal(unavailable.audioKey, undefined)
          assert.equal(unavailable.audioUrl, undefined)
        }
        const unavailable = await api.voicePrepare([text], 'male', 1, 'unavailable-kangkang')
        assert.equal(unavailable.ok, false)
        assert.equal(unavailable.errorCode, 'VOICE_UNAVAILABLE')
        assert.equal(downloads.length, 0, 'Unavailable male voice must not transfer replacement audio')
        reporter.report.cases.push({ name: 'system Kangkang unavailable -> explicit rejection without substitute audio or queued synthesis', pass: true,
          maleAvailable: false, maleMessage: capabilities.maleMessage })
        reporter.save()
        continue
      }
      const prepared = await voice.preparePlanVoiceTexts([text], gender, 1, 'gateway-voice-' + gender, {
        includeRequiredAudio: true, requiredAudioWaitMilliseconds: 15000
      })
      assert.equal(prepared.ok, true, 'Real Chinese voice prepare failed: ' + prepared.message)
      const prepareMilliseconds = performance.now() - began
      const before = downloads.length
      assert.equal(await voice.prefetchRequired([text], gender, { timeoutMs: 30000, concurrency: 1 }), true)
      assert.ok(voice.hasCache(text, gender), 'Required voice resolved before a playable file existed')
      assert.equal(downloads.length, before + 1, 'Missing actual HTTP audio transfer')
      const bytes = fs.readFileSync(downloads[before])
      assert.equal(bytes.subarray(0, 4).toString('ascii'), 'RIFF')
      assert.equal(bytes.subarray(8, 12).toString('ascii'), 'WAVE')
      assert.ok(bytes.length > 44)
      const warmBegan = performance.now()
      await voice.preparePlanVoiceTexts([text], gender, 1, 'gateway-voice-warm-' + gender, {
        includeRequiredAudio: true, requiredAudioWaitMilliseconds: 15000
      })
      await voice.prefetchRequired([text], gender, { timeoutMs: 30000, concurrency: 1 })
      assert.equal(downloads.length, before + 1, 'Cached speech must not download again')
      reporter.report.cases.push({ name: 'actual ' + gender + ' Chinese synthesis in HTTP process -> direct HTTP -> local cached voice',
        pass: true, audioBytes: bytes.length, prepareMilliseconds,
        warmPrepareMilliseconds: performance.now() - warmBegan,
        sampleRate: bytes.readUInt32LE(24), voice: gender === 'male' ? 'Kangkang' : 'system female' })
      reporter.save()
    }
    const texts = ['淘米加足水。米淘洗到水略清，按刻度加水，把内胆放进电饭锅。', '启动电饭锅。按下煮饭键，等电饭锅完成。']
    await voice.preparePlanVoiceTexts(texts, 'female', 2, 'reliability-initial-two', { includeRequiredAudio: true, requiredAudioWaitMilliseconds: 15000 })
    const before = downloads.length
    failOneDownload = true
    await Promise.all([voice.prefetchRequired(texts, 'female', { concurrency: 2 }), voice.prefetchRequired(texts, 'female', { concurrency: 2 })])
    assert.equal(downloads.length, before + 2, 'both real audio files downloaded exactly once after the failed attempt')
    await voice.prefetchRequired(texts, 'female', { concurrency: 2 })
    assert.equal(downloads.length, before + 2, 'warm plan must reuse both local files')
    assert.ok(events.some(event => event.event === 'DOWNLOAD_RETRY'))
    assert.ok(!events.some(event => event.level === 'error'), 'no unexpected product error in successful voice preparation')
    reporter.report.cases.push({ name: '958 two initial Chinese prompts recover an injected HTTP failure and share downloads across concurrent preparation', pass: true })
    reporter.save()
  } finally {
    fs.writeFileSync(path.join(reporter.directory, 'voice-events.json'), JSON.stringify(events, null, 2))
  }
}

async function gatewayVoiceGui(simulator, reporter) {
  const mini = simulator.mini
  reporter.event('Actual WeChat: start real plans with available system voices')
  const selected = await mini.evaluate(async () => {
    const app = getApp()
    const api = app.__cookTest.api
    const list = await api.getRecipes()
    const recipe = list.recipes.find(item => item.owned)
    if (!recipe) throw new Error('No owned recipe in isolated fixture')
    const preview = await api.previewPlan([recipe.id], { summaryOnly: true, includeTimeBlocks: true })
    if (!preview.ok) throw new Error(preview.message)
    app.globalData.selectedRecipeIds = [recipe.id]
    app.globalData.selectedRecipes = [recipe]
    app.globalData.lastPreview = preview
    app.globalData.lastPreviewRecipeKey = recipe.id
    const capabilities = await api.voiceCapabilities()
    if (!capabilities.ok || !capabilities.femaleAvailable) throw new Error('System female fixture voice unavailable')
    return { recipeId: recipe.id, genders: capabilities.maleAvailable ? ['male', 'female'] : ['female'] }
  })
  for (const gender of selected.genders) {
  await simulator.page('/pages/plan/plan')
  await require('./wait').until(() => mini.evaluate(() => {
    const page = getCurrentPages().slice(-1)[0]
    return page.route === 'pages/plan/plan' && page.data.voiceOptionsLoading === false
  }), 'actual system voice capability reply', 15000)
  const began = Date.now()
  await mini.evaluate(selectedGender => {
    getApp().globalData.lastPlan = null
    const page = getCurrentPages().slice(-1)[0]
    page.chooseVoice({ currentTarget: { dataset: { value: selectedGender } } })
    page.startCook()
  }, gender)
  const state = await require('./wait').until(async () => {
    const value = await mini.evaluate(() => {
      const app = getApp()
      const page = getCurrentPages().slice(-1)[0]
      const plan = app.globalData.lastPlan
      return { route: page.route, starting: page.data.starting, button: page.data.startButtonText,
        planId: plan && plan.planId, gender: app.globalData.currentCookVoiceGender,
        tasks: plan && plan.timeline && plan.timeline.length }
    })
    reporter.report.voiceGuiLast = value
    // The successful handler resets "starting" immediately before redirectTo;
    // native navigation may still be pending while lastPlan is already ready.
    if (value.route === 'pages/plan/plan' && value.starting === false && !value.planId && Date.now() - began > 3000) {
      const error = new Error('Actual plan start/voice prepare failed; inspect WeChat error events')
      error.fatal = true
      throw error
    }
    return value.route === 'pages/cook/cook' && value
  }, 'actual voice preparation navigates into cook schedule', 90000)
  assert.equal(state.gender, gender)
  assert.ok(state.planId && state.tasks > 0)
  reporter.report.cases.push({ name: 'official WeChat real plan -> required ' + gender + ' audio through Wasm/TCP -> cook schedule opens',
    pass: true, recipeId: selected.recipeId, milliseconds: Date.now() - began, ...state })
  reporter.save()
  }
}

module.exports = { gatewayVoice, gatewayVoiceGui }