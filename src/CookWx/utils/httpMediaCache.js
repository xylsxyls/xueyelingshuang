'use strict'

const config = require('./config')
const entries = new Map()
const jobs = new Map()
const queue = []
let initialization = null
// Only quota admissions and eviction scans share a queue. Readers and index
// writes are independent; a reader pins its own entry before awaiting disk I/O.
let admissions = Promise.resolve()
let writingIndex = false
let indexDirty = false
let active = 0
let reserved = 0
let reservedVideo = 0
let reservedEntries = 0
let indexGeneration = 0
let serial = 0
let saveTimer = null
let sweepAt = 0
let hits = 0
let downloaded = 0

function directory() { return wx.env.USER_DATA_PATH + '/cook-http-media-v1' }
function fsCall(method, args) {
  return new Promise((resolve, reject) => wx.getFileSystemManager()[method](Object.assign({}, args, { success: resolve, fail: reject })))
}
function admit(action) {
  const pending = admissions.then(action)
  admissions = pending.catch(() => {})
  return pending
}
function path(entry) { return directory() + '/' + entry.file }
function used() { let total = 0; entries.forEach(item => { total += item.bytes }); return total }
function videoUsed() { let total = 0; entries.forEach(item => { if (item.kind === 'video') total += item.bytes }); return total }
async function unlink(file) {
  try { await fsCall('unlink', { filePath: file }); return true } catch (error) {
    return /no such file|not exist|ENOENT/i.test(error.errMsg || '')
  }
}
function scheduleSave() {
  indexDirty = true
  if (saveTimer || writingIndex) return
  saveTimer = setTimeout(() => {
    saveTimer = null
    writingIndex = true
    indexDirty = false
    ;(async () => {
      const records = Array.from(entries.values()).map(item => ({ key: item.key, file: item.file,
        bytes: item.bytes, used: item.used, kind: item.kind }))
      const temporary = directory() + '/index.part'
      await fsCall('writeFile', { filePath: temporary, data: JSON.stringify({ generation: indexGeneration + 1, records }), encoding: 'utf8' })
      // Keep the other committed index intact if unlink/write/rename is interrupted.
      const target = directory() + ((indexGeneration + 1) % 2 ? '/index-a.json' : '/index-b.json')
      if (!await unlink(target)) throw new Error('无法替换媒体缓存索引')
      await fsCall('rename', { oldPath: temporary, newPath: target })
      ++indexGeneration
    })().catch(error => require('./debugLog').warn('MEDIA_CACHE', 'INDEX_SAVE_FAILED', { message: error.errMsg || error.message })).finally(() => {
      writingIndex = false
      if (indexDirty) scheduleSave()
    })
  }, config.MEDIA_CACHE_INDEX_DELAY_MS)
}
async function initialize() {
  if (initialization) return initialization
  initialization = (async () => {
    await fsCall('mkdir', { dirPath: directory(), recursive: true }).catch(async () => {
      await fsCall('access', { path: directory() })
    })
    // Retired cache implementations are no longer instantiated. Only their own
    // recognized generated names can be removed during this cold initialization.
    const retired = [
      ['cook-video-cache', /^[0-9a-f]{2,16}_\d+_\d+\.mp4(?:\.part)?$/],
      ['cook-gateway-media', /^file-\d+-\d+\.(jpg|png)(?:\.part-\d+)?$/],
      ['cook-review-media', /^media-\d+-\d+\.(img|jpg)$/]
    ]
    for (const [folder, pattern] of retired) {
      const base = wx.env.USER_DATA_PATH + '/' + folder
      const listing = await fsCall('readdir', { dirPath: base }).catch(() => ({ files: [] }))
      for (const name of listing.files || []) { if (pattern.test(name)) await unlink(base + '/' + name) }
    }
    let saved = []
    for (const name of ['index-a.json', 'index-b.json']) {
      try {
        const info = await fsCall('stat', { path: directory() + '/' + name })
        if (info.stats.size <= 2 * 1024 * 1024) {
          const record = await fsCall('readFile', { filePath: directory() + '/' + name, encoding: 'utf8' })
          const parsed = JSON.parse(record.data)
          if (Number.isSafeInteger(parsed.generation) && parsed.generation > indexGeneration && Array.isArray(parsed.records)) {
            saved = parsed.records.slice(0, config.MEDIA_CACHE_MAX_ENTRIES)
            indexGeneration = parsed.generation
          }
        }
      } catch (_) { /* An interrupted index write leaves the other generation usable. */ }
    }
    const names = new Set((await fsCall('readdir', { dirPath: directory() })).files || [])
    saved.forEach(item => {
      if (typeof item.key !== 'string' || item.key.length > 2048 || !/^media-[a-z0-9-]+\.(mp4|jpg|png)$/.test(item.file || '') ||
          !names.has(item.file) || entries.has(item.key) || !Number.isSafeInteger(item.bytes) || item.bytes <= 0 || item.bytes > config.VIDEO_CACHE_MAX_SEGMENT_BYTES ||
          !Number.isFinite(item.used) || !['video', 'image'].includes(item.kind)) return
      entries.set(item.key, Object.assign(item, { pins: 0 }))
      names.delete(item.file)
    })
    // Delete only this cache's unfinished/orphaned files; never scan all USER_DATA_PATH.
    for (const name of names) {
      if (/^media-[a-z0-9-]+\.(mp4|jpg|png)(\.part)?$/.test(name) || name === 'index.part') {
        if (!await unlink(directory() + '/' + name)) throw new Error('旧媒体缓存暂时无法清理，请稍后重试')
      }
    }
    await trim(0, '', false)
  })().catch(error => { initialization = null; throw error })
  return initialization
}
function removeEntry(entry) {
  if (entry.removing) return entry.removing
  entry.removing = unlink(path(entry)).then(removed => {
    if (removed && entries.get(entry.key) === entry) entries.delete(entry.key)
    return removed
  }).finally(() => { entry.removing = null })
  return entry.removing
}
async function trim(extra, kind, pressure) {
  const now = Date.now()
  const expired = now - config.MEDIA_CACHE_TTL_MS
  let total = used(), videos = videoUsed()
  const candidates = Array.from(entries.values()).filter(item => !item.pins && !jobs.has(item.key)).sort((a, b) => a.used - b.used)
  for (const item of candidates) {
    if (entries.get(item.key) !== item || item.pins || jobs.has(item.key)) continue
    const full = total + reserved + extra > config.MEDIA_CACHE_MAX_BYTES || entries.size + reservedEntries + (extra > 0 ? 1 : 0) > config.MEDIA_CACHE_MAX_ENTRIES
    const videoFull = kind === 'video' && item.kind === 'video' && videos + reservedVideo + extra > config.VIDEO_CACHE_MAX_BYTES
    if (!pressure && !full && !videoFull && item.used > expired) continue
    if (await removeEntry(item)) {
      // A different download can commit its reservation while unlink is pending.
      total = used()
      videos = videoUsed()
    }
  }
  sweepAt = now
  scheduleSave()
  if (total + reserved + extra > config.MEDIA_CACHE_MAX_BYTES || entries.size + reservedEntries + (extra > 0 ? 1 : 0) > config.MEDIA_CACHE_MAX_ENTRIES ||
      (kind === 'video' && videos + reservedVideo + extra > config.VIDEO_CACHE_MAX_BYTES))
    throw new Error('缓存空间正被播放占用，请稍后重试')
}
function handle(entry) {
  let released = false
  return { path: path(entry), bytes: entry.bytes, release() {
    if (released) return
    released = true
    entry.pins = Math.max(0, entry.pins - 1)
    if (Date.now() - sweepAt >= config.MEDIA_CACHE_SWEEP_MS) admit(() => trim(0, '', false)).catch(() => {})
  } }
}
function download(url, target, maximum) {
  return new Promise((resolve, reject) => {
    let overflow = false
    const task = wx.downloadFile({ url, filePath: target, timeout: config.VIDEO_CACHE_DOWNLOAD_TIMEOUT_MS,
      success: result => result.statusCode === 200 ? resolve() : reject(new Error('媒体 HTTP 状态 ' + result.statusCode)),
      fail: error => reject(new Error(overflow ? '媒体大小超出缓存预算' : error.errMsg || '媒体下载失败')) })
    if (task.onHeadersReceived) task.onHeadersReceived(event => {
      const headers = event.header || {}
      const size = Number(headers['Content-Length'] || headers['content-length'])
      if (size > maximum) { overflow = true; task.abort() }
    })
    if (task.onProgressUpdate) task.onProgressUpdate(event => {
      if (event.totalBytesWritten > maximum || event.totalBytesExpectedToWrite > maximum) { overflow = true; task.abort() }
    })
  })
}
async function run(job) {
  // Leave an in-flight transfer intact to preserve downloaded traffic, but do not
  // start a queued transfer once every interested page/seek has gone away.
  if (!job.interests.some(current => current())) throw new Error('媒体请求已取消')
  let reservation = false
  const file = 'media-' + Date.now().toString(36) + '-' + (++serial).toString(36) + '.' + job.format
  const temporary = directory() + '/' + file + '.part'
  const target = directory() + '/' + file
  try {
    await admit(async () => { await trim(job.bytes, job.kind, false); reserved += job.bytes; ++reservedEntries; if (job.kind === 'video') reservedVideo += job.bytes; reservation = true })
    if (!job.interests.some(current => current())) throw new Error('媒体请求已取消')
    await download(job.url, temporary, job.bytes)
    const info = await fsCall('stat', { path: temporary })
    if (info.stats.size !== job.bytes) throw new Error('媒体文件不完整，请重试')
    await fsCall('rename', { oldPath: temporary, newPath: target })
    {
      const entry = { key: job.key, file, bytes: job.bytes, kind: job.kind, used: Date.now(), pins: job.waiters }
      reserved -= job.bytes; --reservedEntries; if (job.kind === 'video') reservedVideo -= job.bytes; reservation = false
      entries.set(job.key, entry)
      downloaded += job.bytes
      scheduleSave()
      return entry
    }
  } catch (error) {
    await unlink(temporary)
    await unlink(target)
    // Space failures clean unpinned old entries, without automatically repeating the transfer.
    if (/space|quota|limit|空间|存储/i.test(error.errMsg || error.message || '')) await admit(() => trim(0, '', true)).catch(() => {})
    throw error
  } finally {
    if (reservation) { reserved -= job.bytes; --reservedEntries; if (job.kind === 'video') reservedVideo -= job.bytes }
  }
}
function pump() {
  while (active < config.MEDIA_DOWNLOAD_CONCURRENCY && queue.length) {
    queue.sort((a, b) => b.priority - a.priority || a.order - b.order)
    const job = queue.shift()
    ++active
    run(job).then(entry => {
      jobs.delete(job.key)
      job.resolve(entry)
    }, error => { jobs.delete(job.key); job.reject(error) }).finally(() => { --active; pump() })
  }
}

// Caller must obtain a current authorized descriptor before using a private cache key.
// The returned pin must outlive the decoder/image element using its file.
async function acquire(owner, resource, lease, kind, priority = 100, isCurrent = () => true) {
  if (!owner || !resource || !lease || !lease.version || !/^https?:\/\/[^\s]+$/.test(lease.url || '')) throw new Error('媒体授权信息无效')
  const bytes = Number(lease.bytes)
  const format = kind === 'video' ? 'mp4' : lease.format
  const limit = kind === 'video' ? config.VIDEO_CACHE_MAX_SEGMENT_BYTES : config.MEDIA_IMAGE_MAX_BYTES
  if (!Number.isSafeInteger(bytes) || bytes <= 0 || bytes > limit || !['mp4', 'jpg', 'png'].includes(format)) throw new Error('媒体大小或格式超出限制')
  const key = JSON.stringify([owner, resource, lease.cacheKey || lease.version])
  if (key.length > 2048) throw new Error('媒体标识过长')
  if (!isCurrent()) throw new Error('媒体请求已取消')
  await initialize()
  for (;;) {
    if (!isCurrent()) throw new Error('媒体请求已取消')
    const cached = entries.get(key)
    if (!cached) break
    if (cached.bytes !== bytes || cached.kind !== kind || !cached.file.endsWith('.' + format)) throw new Error('同一媒体版本的内容信息不一致')
    if (cached.removing) { if (!await cached.removing) throw new Error('无法清理媒体缓存'); continue }
    ++cached.pins
    if (!cached.check) {
      cached.check = fsCall('stat', { path: path(cached) }).then(info => info.stats.size === bytes, () => false)
        .finally(() => { cached.check = null })
    }
    if (await cached.check) {
      if (!isCurrent()) { --cached.pins; throw new Error('媒体请求已取消') }
      cached.used = Date.now(); ++hits; scheduleSave()
      return handle(cached)
    }
    --cached.pins
    if (cached.pins) throw new Error('正在使用的媒体文件已损坏')
    if (!await removeEntry(cached)) throw new Error('无法清理损坏缓存')
  }
  let job = jobs.get(key)
  if (job && (job.bytes !== bytes || job.format !== format || job.kind !== kind)) throw new Error('在途媒体版本信息不一致')
  if (!job) {
    if (jobs.size >= config.MEDIA_DOWNLOAD_QUEUE_LIMIT) throw new Error('媒体下载队列繁忙')
    job = { key, bytes, format, kind, url: lease.url, priority, order: ++serial, waiters: 0, interests: [] }
    job.promise = new Promise((resolve, reject) => { job.resolve = resolve; job.reject = reject })
    jobs.set(key, job); queue.push(job)
  }
  ++job.waiters
  job.interests.push(isCurrent)
  job.priority = Math.max(job.priority, priority)
  pump()
  return handle(await job.promise)
}
function maintain() {
  return initialize().then(() => admit(() => trim(0, '', false))).catch(error => {
    require('./debugLog').warn('MEDIA_CACHE', 'MAINTENANCE_FAILED', { message: error.errMsg || error.message })
  })
}
function snapshot() { return { entries: entries.size, bytes: used(), reserved, reservedEntries, active, queued: queue.length, hits, downloadedBytes: downloaded } }

module.exports = { acquire, maintain, snapshot }