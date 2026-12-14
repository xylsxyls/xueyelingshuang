'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const vm = require('node:vm')
const path = require('node:path')
const root = path.resolve(__dirname, '../../CookWx')
const flush = () => new Promise(resolve => setImmediate(resolve))
function load(file, context) {
  const module = { exports: {} }
  vm.runInNewContext(fs.readFileSync(path.join(root, file), 'utf8'), { module, console, setTimeout, clearTimeout, ...context })
  return module.exports
}

test('951 登录页切换途中不更新不存在的原生标签，真正tab调用失败仍报告', () => {
  let current = { route: 'pages/home/home' }, token = '', tick, calls = 0, warnings = 0
  const tab = load('utils/tabBar.js', { getCurrentPages: () => [current], getApp: () => ({ globalData: { token } }),
    require: () => ({ warn() { warnings++ } }), wx: { nextTick: fn => { tick = fn }, setTabBarItem(options) {
      calls++; options.fail({ errMsg: 'unexpected failure' })
    } } })
  tab.showRefresh(); tick(); assert.equal(calls, 0)
  token = 'verified'; tab.showRefresh(); current = { route: 'pages/auth/login/login' }; tick(); assert.equal(calls, 0)
  current = { route: 'pages/home/home' }; tab.showRefresh(); tick(); assert.equal(calls, 1); assert.equal(warnings, 1)
})

test('952 语音持续断流最多三次，合并并发下载且不生成虚假本地缓存', async () => {
  let downloads = 0, fetches = 0
  const noop = () => {}
  const api = { voicePrepare: async () => ({ ok: true, items: [{ text: '淘米', voiceId: 'one', required: true,
    audioUrl: 'http://localhost/audio/one.wav', audioBytes: 200000 }] }), voiceFetch: () => { fetches++; throw new Error('unexpected') } }
  const config = { NETWORK_TRANSPORT: 'gateway', VOICE_TTS_PROVIDER: 'server', VOICE_TTS_PROVIDER_SERVER: 'server',
    VOICE_SERVER_TTS_PATH: '/api/voice/tts', VOICE_AUDIO_DOWNLOAD_RETRY_DELAY_MS: 1 }
  const voice = load('utils/voice.js', { require: name => ({ './config': config, './api': api,
    './debugLog': { info: noop, warn: noop, error: noop } })[name], wx: { getStorageSync: noop,
    downloadFile(options) { downloads++; queueMicrotask(() => { options.fail({ errMsg: 'socket hang up' }); options.complete() }) } }, queueMicrotask })
  await voice.preparePlanVoiceTexts(['淘米'], 'female', 1, '')
  const result = await Promise.allSettled([voice.prefetchRequired(['淘米'], 'female'), voice.prefetchRequired(['淘米'], 'female')])
  assert.equal(result.every(item => item.status === 'rejected'), true)
  assert.equal(downloads, 3); assert.equal(fetches, 0); assert.equal(voice.hasCache('淘米', 'female'), false)
})

test('953 诊断只在可见且已核验时读取，隐藏后的响应不再写界面', async () => {
  let definition, release, count = 0, timer
  const state = { connected: false, recovering: true, sessionMarker: 'u:s' }
  const globalData = { networkTiming: { route: '/api/videos/playback', sampledAt: Date.now(), totalMs: 51,
    localQueueMs: 3, queueMs: 7, serverAdmissionMs: 7, serverDispatchMs: 0, workMs: 1 } }
  load('components/networkStatus/networkStatus.js', { Component: value => { definition = value },
    require: name => name.endsWith('/api') ? { isStaleError: () => false, getNetworkStats() { count++; return new Promise(resolve => { release = resolve }) } } : { snapshot: () => state },
    setTimeout: fn => { timer = fn; return 1 }, clearTimeout() {}, getApp: () => ({ globalData }) })
  const owner = { ...definition.methods, data: {}, setData(patch) { Object.assign(this.data, patch) } }
  definition.lifetimes.attached.call(owner); await flush(); assert.equal(count, 0)
  state.connected = true; timer(); assert.equal(count, 1)
  definition.pageLifetimes.hide.call(owner); const label = owner.data.label
  release({ ok: true, mediaKbps: 3000, capacityKbps: 4000 }); await flush(); assert.equal(owner.data.label, label)
  definition.pageLifetimes.show.call(owner); assert.equal(count, 2)
  release({ ok: true, mediaKbps: 1250, capacityKbps: 4000, connections: 2 }); await flush()
  assert.match(owner.data.label, /1\.25 Mbps \/ 4 Mbps/)
  assert.match(owner.data.details, /不含网关/)
  assert.match(owner.data.label, /最近接口 51ms/)
  assert.match(owner.data.details, /客户端排队 3ms，接入及核验 7ms，工作线程排队 0ms，业务 1ms/)
  definition.lifetimes.detached.call(owner)
})

test('954 菜单缩略图使用小封面地址，完整头图仍保留原图', () => {
  const assets = load('utils/recipeAssets.js', { require: () => ({ NETWORK_TRANSPORT: 'gateway' }) })
  const recipe = assets.normalize({ posterUrl: '/api/videos/poster?videoId=one' })
  assert.match(recipe.thumbnailUrl, /size=thumb$/)
  assert.equal(recipe.posterUrl.includes('size=thumb'), false)
  assert.equal(assets.normalize({ coverImageUrl: '/api/videos/poster?videoId=cover', posterUrl: '/api/videos/poster?videoId=one' }).thumbnailUrl,
    'cook://gateway/api/videos/poster?videoId=cover&size=thumb')
  assert.equal(assets.normalize({ coverImageId: 'square', coverImageUrl: '/api/videos/file?videoId=square' }).thumbnailUrl,
    'cook://gateway/api/videos/poster?videoId=square&size=thumb')
})

test('959 图片缓存首次下载前只回收自身历史图片，保留视频与未知文件', async () => {
  const removed = []
  const host = { mkdir: options => options.success(), stat: options => options.fail({ errMsg: 'ENOENT' }),
    readdir: options => options.success({ files: options.dirPath.endsWith('/cook-gateway-media')
      ? ['file-123-1.jpg', 'file-123-2.png.part-1', 'file-123-3.mp4', 'user-photo.jpg'] : [] }),
    unlink(options) { removed.push(options.filePath); options.success() } }
  const cache = load('utils/httpMediaCache.js', { require: name => name === './config' ? {} : { warn(...args) { assert.fail(args.join(' ')) } },
    setTimeout: () => 1, wx: { env: { USER_DATA_PATH: '/user' }, getFileSystemManager: () => host } })
  await cache.maintain()
  assert.deepEqual(removed, ['/user/cook-gateway-media/file-123-1.jpg', '/user/cook-gateway-media/file-123-2.png.part-1'])
})

test('960 失效语音租约重新申请一次地址，不重复合成、不对403盲重试', async () => {
  let downloads = 0, fetches = 0, warnings = 0
  const noop = () => {}
  const config = { NETWORK_TRANSPORT: 'gateway', VOICE_TTS_PROVIDER: 'server', VOICE_TTS_PROVIDER_SERVER: 'server', VOICE_SERVER_TTS_PATH: '/api/voice/tts' }
  const voice = load('utils/voice.js', { queueMicrotask, require: name => ({ './config': config,
    './debugLog': { info: noop, warn() { warnings++ }, error: noop },
    './api': { voicePrepare: async () => ({ ok: true, items: [{ text: '淘米', voiceId: 'one', required: true, audioUrl: 'http://localhost/expired.wav' }] }),
      voiceFetch: async () => { fetches++; return { ok: true, ready: true, audioUrl: 'http://localhost/fresh.wav' } } } })[name],
    wx: { getStorageSync: noop, downloadFile(options) { downloads++; queueMicrotask(() => {
      options.success(options.url.endsWith('/expired.wav') ? { statusCode: 403 } : { statusCode: 200, tempFilePath: '/voice-local.wav' }); options.complete()
    }) } } })
  await voice.preparePlanVoiceTexts(['淘米'], 'female', 1, '')
  await voice.prefetchRequired(['淘米'], 'female')
  assert.equal(downloads, 2); assert.equal(fetches, 1); assert.equal(warnings, 0)
  assert.equal(voice.hasCache('淘米', 'female'), true)
})

test('961 页面仅在重新核验成功时刷新只读数据，隐藏/停止后不复活请求', () => {
  let listener, reads = 0, stopped = 0
  const gateway = { snapshot: () => ({ connected: true }), subscribe(fn) { listener = fn; fn({ connected: true }); return () => { stopped++ } } }
  const recovery = load('utils/pageRecovery.js', { require: name => name === './config' ? { NETWORK_TRANSPORT: 'gateway' } : gateway })
  const page = { pageActive: true }
  recovery.watch(page, () => { reads++ })
  listener({ connected: true }); assert.equal(reads, 0)
  listener({ connected: false }); listener({ connected: true }); assert.equal(reads, 1)
  page.pageActive = false; listener({ connected: false }); listener({ connected: true }); assert.equal(reads, 1)
  recovery.stop(page); assert.equal(stopped, 1)
})
