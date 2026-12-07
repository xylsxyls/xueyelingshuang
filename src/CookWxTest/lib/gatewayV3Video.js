'use strict'

const assert = require('node:assert/strict')
const { until } = require('./wait')

async function gatewayV3Video(simulator, reporter, probeOnly = false) {
  const backend = await simulator.mini.evaluate(() => getApp().__cookTest.config.VIDEO_PLAYER_BACKEND)
  if (backend === 'local-segments') return checkLocalClips(simulator, reporter)
  if (backend === 'http-native')
    return require('./gatewayHttpVideoGui').checkHttpVideoGui(simulator, reporter)
  const mini = simulator.mini
  reporter.event('Start actual WeChat video seek timing (screenshot API omitted)')
  reporter.report.videoRuntime = await mini.evaluate(() => getApp().__cookTest.gateway.getClient().then(client => {
    const network = client.network.connection()
    const clock = network.options.clock()
    const wall = Date.now()
    return new Promise(resolve => setTimeout(() => resolve({
      deadlineScheduler: network.schedulePump.toString().includes('pumpTimerAt'),
      socketDeadlineScheduler: network.socket.schedule.toString().includes('timerAt'),
      clockElapsed: network.options.clock() - clock, wallElapsed: Date.now() - wall
    }), 100))
  }))
  reporter.save()
  await simulator.page('/pages/home/home', true)
  await until(() => mini.evaluate(() => {
    const page = getCurrentPages().slice(-1)[0]
    return page.data.feed && page.data.feed.some(item => !!item.videoUrl)
  }), 'real feed fixture before selecting a fresh cache namespace', 15000)
  // Give the owned cache a fresh namespace. Keep the real source URL unchanged:
  // a real feed refresh must not undo a test-only URL and reset the player.
  reporter.report.videoOwnedCleanup = await mini.evaluate(async scope => {
    const directory = wx.env.USER_DATA_PATH + '/cook-video-cache/'
    const host = wx.getFileSystemManager()
    const listing = await new Promise(resolve => host.readdir({ dirPath: directory, success: resolve, fail: () => resolve({ files: [] }) }))
    const owned = listing.files.filter(name => /^[0-9a-f]{2,16}-v3-smoke-\d{13}-\d+_\d+_\d+\.mp4(?:\.part(?:\.part-\d+)?)?$/.test(name))
    for (const name of owned) await new Promise((resolve, reject) => host.unlink({ filePath: directory + name, success: resolve, fail: reject }))
    const cache = getApp().__cookTest.cache
    const videoKey = cache.videoKey
    cache.videoKey = function(id, url) { return videoKey.call(this, id, url + '|' + scope) }
    return owned
  }, reporter.report.runId)
  // Returning from another tab may retain a paused state. Start through the
  // real page gesture handler, just as the user taps the player; never assign
  // time, duration, a file path or a successful playback state in this test.
  await mini.evaluate(() => {
    const page = getCurrentPages().slice(-1)[0]
    if (page.data.videoPaused) page.onVideoTap({ currentTarget: { dataset: { index: page.data.currentIndex } } })
  })
  const read = () => mini.evaluate(() => {
    const page = getCurrentPages().slice(-1)[0]
    const index = page.data.currentIndex
    const player = page.selectComponent('#feedPlayer' + index)
    return { route: page.route, index, duration: page.data.videoDurationSeconds, current: page.data.videoCurrentSeconds,
      hint: page.data.progressHintText, paused: page.data.videoPaused, pending: page.pendingSeek || null,
      player: player && { position: player.currentPosition(), status: player.data.status, generation: player._generation,
        nativeNodes: player.data.previewSegments, loading: player._loadInFlight }, seeks: (wx.__cookTestSeeks || []).slice(-12),
      fileStages: (wx.__cookFileStages || []).slice(-12) }
  })
  // Poll only small state. Large IO histories sent through the automation
  // bridge on every iteration compete with the runtime being measured.
  const profile = () => mini.evaluate(() => ({
    ioSamples: (wx.__cookFileIoSamples || []).slice(-2500),
    requests: (wx.__cookRpcStages || []).slice(-100),
    nativeEvents: (wx.__cookNativeEvents || []).slice(-100),
    implementation: wx.__cookNetworkImplementation,
    fileErrors: wx.__cookFileErrors,
    wasmCpu: wx.__cookWasmCpu
  }))
  try {
    await until(async () => {
      const value = await read()
      reporter.report.videoLast = value
      return value.duration > 0 && value.player && value.player.position > .2
    }, 'real WeChat first video advances before seek', 45000)
    if (probeOnly) {
      const file = reporter.report.videoLast.player.nativeNodes.find(node => node.ready).path
      await simulator.page('/pages/nativeProbe/native?file=' + encodeURIComponent(file) + '&target=1.5')
      try {
        await until(() => mini.evaluate(() => (wx.__cookNativeProbe || []).filter(event => event.type === 'timeupdate').length > 2),
          'plain official native video sends real playback events', 15000)
      } finally {
        reporter.report.nativeProbe = await mini.evaluate(() => ({ data: getCurrentPages().slice(-1)[0].data, events: wx.__cookNativeProbe }))
        reporter.save()
      }
      return
    }
    const measurements = []
    for (const fraction of [0.25, 0.60, 0.05]) {
      reporter.event('Actual WeChat seek fraction=' + fraction)
      const began = await mini.evaluate(value => {
        const page = getCurrentPages().slice(-1)[0]
        const index = page.data.currentIndex
        const duration = page.data.videoDurationSeconds
        const startedAt = Date.now()
        const event = { detail: { value: Math.round(value * 1000) }, currentTarget: { dataset: { index } } }
        page.onProgressChanging(event)
        const hint = page.data.progressHintText
        page.onProgressChange(event)
        return { duration, hint, startedAt, target: duration * value }
      }, fraction)
      assert.ok(began.duration > 0 && began.hint && !began.hint.startsWith('0:00/0:00'), 'Progress drag lost its duration')
      const ready = await until(async () => {
        const value = await read()
        reporter.report.videoLast = value
        const seek = value.seeks.find(item => item.at >= began.startedAt && Math.abs(item.requested - began.target) < .001)
        return seek && { value, seek }
      }, 'real native video confirms seek ' + fraction, 45000)
      assert.ok(ready.value.duration > 0)
      await until(async () => {
        const value = await read()
        reporter.report.videoLast = value
        return value.player && value.player.position > ready.seek.actual + .2
      }, 'native playback advances after seek ' + fraction, 10000)
      const samples = await profile()
      reporter.report.videoProfile = samples
      const stages = ready.value.fileStages.filter(item => item.at >= began.startedAt)
      const io = {}
      samples.ioSamples.filter(item => item.at >= began.startedAt).forEach(item => {
        if (!io[item.name]) io[item.name] = { calls: 0, milliseconds: 0 }
        io[item.name].calls++; io[item.name].milliseconds += item.milliseconds
      })
      measurements.push({ fraction, target: began.target, hint: began.hint, seekMilliseconds: ready.seek.at - began.startedAt,
        actual: ready.seek.actual, nativeNodes: ready.value.player.nativeNodes.length, stages, io,
        requests: samples.requests.filter(item => item.at >= began.startedAt),
        nativeEvents: samples.nativeEvents.filter(item => item.at >= began.startedAt) })
      reporter.report.videoSeeks = measurements
      reporter.save()
    }
    reporter.report.cases.push({ name: 'official WeChat native video: progress retains duration, three seeks and subsequent playback advance', pass: true })
    const steady = { samples: [], generations: [], maximumStallMilliseconds: 0 }
    let lastPosition = reporter.report.videoLast.player.position
    const initialPosition = lastPosition
    let advancedAt = Date.now()
    await until(async () => {
      const sample = await mini.evaluate(() => {
        const page = getCurrentPages().slice(-1)[0]
        const player = page.selectComponent('#feedPlayer' + page.data.currentIndex)
        return { at: Date.now(), position: player.currentPosition(), generation: player._generation,
          nodes: player.data.previewSegments.length, loading: player._loadInFlight, status: player.data.status }
      })
      steady.samples.push(sample)
      if (sample.nodes > 2 || sample.position + .3 < lastPosition) {
        const error = new Error('Native segment handoff exceeded its node budget or moved playback backwards')
        error.fatal = true
        throw error
      }
      if (sample.position > lastPosition + .1) {
        steady.maximumStallMilliseconds = Math.max(steady.maximumStallMilliseconds, Date.now() - advancedAt)
        advancedAt = Date.now()
        lastPosition = sample.position
      }
      if (!steady.generations.includes(sample.generation)) steady.generations.push(sample.generation)
      reporter.report.videoSteady = steady
      return sample.position >= initialPosition + 12 && steady.generations.length >= 3
    }, 'native playback crosses at least two more TCP-cached segment boundaries', 30000)
    assert.ok(steady.maximumStallMilliseconds < 4000, 'Continuous playback stalled for four seconds at a cached handoff')
    reporter.report.cases.push({ name: 'actual native playback crosses multiple prefetched TCP segments; bounded nodes and no four-second handoff stall', pass: true })
    const warm = await mini.evaluate(() => {
      const page = getCurrentPages().slice(-1)[0]
      const index = page.data.currentIndex
      const event = { detail: { value: 50 }, currentTarget: { dataset: { index } } }
      const began = Date.now()
      page.onProgressChanging(event)
      page.onProgressChange(event)
      return began
    })
    const warmed = await until(async () => {
      const value = await read()
      return value.seeks.find(item => item.at >= warm && Math.abs(item.requested - value.duration * .05) < .001)
    }, 'actual native warm-cache seek', 10000)
    reporter.report.videoWarmSeekMilliseconds = warmed.at - warm
    assert.ok(reporter.report.videoWarmSeekMilliseconds < 4000, 'Cached seek waited four seconds')
    reporter.report.cases.push({ name: 'previously downloaded TCP segment seeks from the local cache', pass: true })
    reporter.save()
  } finally {
    try { reporter.report.videoFinalProfile = await profile() } catch (_) {}
    reporter.save()
  }
}

module.exports = { gatewayV3Video }

// Check the real local decoder clock, the program's seek acknowledgement and
// a local cache hit after passing the first prefetch boundary.
async function checkLocalClips(simulator, reporter) {
  const mini = simulator.mini
  await simulator.page('/pages/home/home', true)
  const read = () => mini.evaluate(() => {
    const page = getCurrentPages().slice(-1)[0]
    const player = page.selectComponent('#feedPlayer' + page.data.currentIndex)
    if (!player) return null
    return { metrics: player.resourceSnapshot(), sources: player.data.slots.map(slot => slot.path),
      cacheDirectory: wx.env.USER_DATA_PATH + '/cook-http-media-v1/',
      seeks: (wx.__cookTestSeeks || []).slice(-4) }
  })
  const played = await until(async () => {
    const state = await read()
    reporter.report.localPlayback = state
    return state && state.metrics.position > 3.2 && state.sources.length && state
  }, 'WeChat decoder crosses the local segment boundary', 45000)
  assert.ok(played.sources.every(source => source.startsWith(played.cacheDirectory) && source.endsWith('.mp4')),
    'Decoder source must belong to the actual WeChat USER_DATA_PATH on this platform')
  const began = await mini.evaluate(() => {
    const page = getCurrentPages().slice(-1)[0]
    const event = { currentTarget: { dataset: { index: page.data.currentIndex } }, detail: { value: 0 } }
    const began = Date.now()
    page.onProgressChanging(event)
    page.onProgressChange(event)
    return began
  })
  const resumed = await until(async () => {
    const state = await read()
    reporter.report.localRewind = state
    return state && state.seeks.some(s => s.at >= began && s.requested === 0 && Math.abs(s.actual) < 0.75) && state
  }, 'WeChat decoder confirms return to cached first clip', 15000)
  assert.ok(resumed.metrics.cache.hits > played.metrics.cache.hits)
  assert.ok(resumed.metrics.decoders <= 2)
  reporter.report.cases.push({ name: 'WeChat local-only decoder crosses segment boundary and seeks to cached first clip',
    pass: true, firstFrameMs: played.metrics.firstFrameMs, seekMs: resumed.metrics.seekMs })
  reporter.save()
}
