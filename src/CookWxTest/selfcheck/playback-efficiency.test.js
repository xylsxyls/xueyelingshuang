'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const flush = () => new Promise(resolve => setImmediate(resolve))
function moduleFrom(file, context) {
  const module = { exports: {} }
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, '../../CookWx', file), 'utf8'), { module, exports: module.exports, ...context })
  return module.exports
}

test('日志只首次同步读取，连续事件合并异步写，写入途中清空不会复活旧日志', () => {
  let reads = 0, timer; const writes = []
  const log = moduleFrom('utils/debugLog.js', { console: {}, setTimeout: fn => { timer = fn; return 1 }, clearTimeout() {},
    wx: { getStorageSync() { reads++; return [] }, setStorage: options => writes.push(options) } })
  for (let i = 0; i < 600; i++) log.info('TEST', String(i), 'a'.repeat(5000))
  assert.equal(reads, 1); assert.equal(writes.length, 0); assert.equal(log.readLogs().length, 500)
  assert.equal(log.readLogs()[0].detail.length, 4096)
  timer(); assert.equal(writes.length, 1)
  log.clear(); writes[0].success(); writes[0].complete(); timer()
  assert.equal(writes.length, 2); assert.equal(writes[1].data.length, 0)
})

test('懒加载图片只有进入观察范围才请求，离开页面的晚到结果不更新', async () => {
  let definition, observe, calls = 0, release
  moduleFrom('components/gateway-image/gateway-image.js', { Component: value => { definition = value },
    require: name => ({ '../../utils/config': { NETWORK_TRANSPORT: 'gateway' },
      '../../utils/cookGateway': { subscribe: () => () => {}, snapshot: () => ({ connected: true, userId: 'u' }) },
      '../../utils/gatewayMediaCache': { isGatewayMedia: () => true, acquire() { calls++; return new Promise(resolve => { release = resolve }) } } })[name] })
  const owner = { ...definition.methods, properties: { src: '/api/videos/poster?videoId=v', lazyLoad: true }, data: {},
    setData(data) { Object.assign(this.data, data) }, createIntersectionObserver: () => ({ relativeToViewport() { return this },
      observe(selector, fn) { observe = fn }, disconnect() {} }) }
  definition.lifetimes.attached.call(owner); definition.lifetimes.ready.call(owner)
  assert.equal(calls, 0); observe({ intersectionRatio: 0 }); assert.equal(calls, 0)
  observe({ intersectionRatio: 1 }); assert.equal(calls, 1)
  definition.lifetimes.detached.call(owner); release({ path: '/local/image', release() {} }); await flush()
  assert.notEqual(owner.data.resolvedSource, '/local/image')
})

test('短断线同用户复用已下载图片，退出后旧任务不能污染同名新会话', async () => {
  let listener, state = { connected: true, userId: 'u', sessionMarker: 'u:1' }
  let resolveLease, requests = 0
  const gateway = { subscribe(fn) { listener = fn }, snapshot: () => state }
  const cached = new Map()
  const files = { acquire: async (owner, url, lease) => {
    const key = owner + ':' + lease.cacheKey
    if (!cached.has(key)) cached.set(key, '/local/' + cached.size)
    return { path: cached.get(key), release() {} }
  } }
  const api = { getImageLease() { requests++; return new Promise(resolve => { resolveLease = resolve }) } }
  const media = moduleFrom('utils/gatewayMediaCache.js', { require: name => ({
    './cookGateway': gateway, './httpMediaCache': files, './api': api, './config': { MEDIA_LEASE_REUSE_MS: 30000 }
  })[name] })
  const url = '/api/videos/poster?videoId=v'
  const lease = { ok: true, expiresInSeconds: 60, cacheKey: 'original' }
  const first = media.acquire(url)
  resolveLease(lease)
  const original = await first
  state = { connected: false }; listener(state)
  state = { connected: true, userId: 'u', sessionMarker: 'u:2' }; listener(state)
  const again = media.acquire(url); resolveLease(lease)
  assert.equal((await again).path, original.path); assert.equal(cached.size, 1)
  const old = media.acquire(url + '2')
  state = { connected: true, userId: 'v', sessionMarker: 'v:1' }; listener(state)
  resolveLease(lease); await assert.rejects(old, /状态已变化/)
  assert.equal(requests, 3); assert.equal(cached.size, 1)
})

test('视频上传已完成但状态查询失败，重试仅查询；图片上传不等待视频处理', async () => {
  let uploads = 0, probes = 0, readable = 0, fail = true
  const processing = { async waitForVideo() { probes++; if (fail) throw new Error('query timeout') } }
  const api = { async uploadVideoStart() { uploads++; return { ok: true, uploadId: 'upload' } },
    async uploadVideoChunk(id, offset, data) { return { ok: true, receivedBytes: offset + data.byteLength } },
    async uploadVideoComplete() { return { ok: true, video: { id: 'video' } } }, cancelVideoUpload: async () => {} }
  const upload = moduleFrom('utils/videoUpload.js', { require: name => ({ './api': api, './config': {}, './videoProcessing': processing })[name],
    wx: { getFileSystemManager: () => ({ readFile(options) { readable++; options.success({ data: new ArrayBuffer(options.length) }) } }) } })
  await assert.rejects(upload.uploadVideoFile('/video', 'v.mp4', 100), /timeout/)
  fail = false; assert.equal((await upload.uploadVideoFile('/video', 'v.mp4', 100)).id, 'video')
  assert.equal(uploads, 1); assert.equal(readable, 1); assert.equal(probes, 2)
  await upload.uploadVideoFile('/image', 'i.jpg', 100, null, 'image')
  assert.equal(uploads, 2); assert.equal(probes, 2)
})

test('上传后的处理查询有限退避，账号切换拒绝晚到的成功', async () => {
  let queries = 0, owner = 'first', release
  const delays = []
  const processing = moduleFrom('utils/videoProcessing.js', { require: name => name === './config' ? {} : {
    getVideoProcessing: async () => { queries++; return queries < 3 ? { ok: true, ready: false, processingState: 'queued' } : { ok: true, ready: true } }
  }, setTimeout(fn, delay) { delays.push(delay); Promise.resolve().then(fn) } })
  assert.equal((await processing.waitForVideo('v', owner, () => owner)).ready, true)
  assert.equal(queries, 3); assert.ok(delays.every(delay => delay >= 3000 && delay <= 10000))
  const stale = moduleFrom('utils/videoProcessing.js', { require: name => name === './config' ? {} : {
    getVideoProcessing: () => new Promise(resolve => { release = resolve })
  }, setTimeout })
  const waiting = stale.waitForVideo('v', owner, () => owner)
  owner = 'second'; release({ ok: true, ready: true })
  await assert.rejects(waiting, /账号已切换/)
})

test('后台处理查询超时后停止，不无限轮询或冒充就绪', async () => {
  let now = 0, queries = 0
  const processing = moduleFrom('utils/videoProcessing.js', { Date: { now: () => now },
    require: name => name === './config' ? { VIDEO_PROCESSING_TIMEOUT_MS: 4000 } : {
      async getVideoProcessing() { queries++; return { ok: true, ready: false, processingState: 'processing' } }
    }, setTimeout(fn, delay) { now += delay; Promise.resolve().then(fn) } })
  await assert.rejects(processing.waitForVideo('v', 'u', () => 'u'), /仍在后台处理/)
  assert.equal(queries, 2)
})
test('回看已缓存片段可以在另一个片段等待磁盘淘汰时立即命中', async () => {
  const config = Object.assign({}, require('../../CookWx/utils/config'), {
    MEDIA_CACHE_MAX_ENTRIES: 2, MEDIA_CACHE_TTL_MS: 3600000
  })
  const key = id => JSON.stringify(['user', id, id])
  const records = ['old', 'playing'].map((id, i) => ({ key: key(id), file: 'media-' + id + '.mp4',
    kind: 'video', bytes: 12, used: Date.now() - 10000 + i }))
  let finishRemoval
  const fs = {
    mkdir: options => options.success(),
    readdir: options => options.success({ files: options.dirPath.endsWith('/cook-http-media-v1') ? records.map(r => r.file) : [] }),
    readFile: options => options.success({ data: JSON.stringify({ records, generation: 1 }) }),
    stat: options => options.path.endsWith('index-b.json') ? options.fail({ errMsg: 'ENOENT' }) : options.success({ stats: { size: 12 } }),
    unlink: options => { if (options.filePath.endsWith('media-old.mp4')) finishRemoval = options.success; else options.success() },
    rename: options => options.success()
  }
  let downloads = 0
  const cache = moduleFrom('utils/httpMediaCache.js', { require: () => config, setTimeout: () => 1,
    wx: { env: { USER_DATA_PATH: '/user' }, getFileSystemManager: () => fs,
      downloadFile(options) { ++downloads; queueMicrotask(() => options.success({ statusCode: 200 })); return {} } } })
  const get = id => cache.acquire('user', id, { version: 'v', cacheKey: id, url: 'https://media.invalid/file', bytes: 12 }, 'video')
  const incoming = get('new')
  await flush()
  assert.equal(typeof finishRemoval, 'function')
  let hit
  const playing = get('playing').then(value => { hit = value })
  try {
    await flush()
    assert.ok(hit)
    assert.match(hit.path, /media-playing[.]mp4$/)
    assert.equal(downloads, 0)
  } finally {
    finishRemoval()
    await playing
    if (hit) hit.release()
    ;(await incoming).release()
  }
  assert.equal(downloads, 1)
})
