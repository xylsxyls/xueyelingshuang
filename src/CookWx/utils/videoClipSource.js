'use strict'

const api = require('./api')
const config = require('./config')
const gateway = require('./cookGateway')
const cache = require('./httpMediaCache')

// One immutable video version and one verified account per playback session.
// Signed URLs are authorization metadata, never cache identities.
class VideoClipSource {
  constructor(videoId) {
    this.videoId = videoId
    this.marker = gateway.snapshot().sessionMarker
    this.owner = gateway.snapshot().userId
    this.version = ''
    this.duration = 0
    this.initial = config.VIDEO_CACHE_INITIAL_SECONDS
    this.next = config.VIDEO_CACHE_NEXT_SECONDS
    this.records = new Map()
    this.pending = new Map()
    this.closed = false
  }
  valid() { const state = gateway.snapshot(); return !this.closed && state.connected && this.marker && state.sessionMarker === this.marker }
  indexAt(position) { return position < this.initial ? 0 : 1 + Math.floor((position - this.initial) / this.next) }
  async descriptor(index, priority) {
    if (!this.valid()) throw new Error('连接恢复中，请稍后重试播放')
    const existing = this.records.get(index)
    if (existing && existing.deadline > Date.now()) return existing
    if (this.pending.has(index)) return this.pending.get(index)
    if (this.pending.size >= 4) throw new Error('正在定位视频，请稍候')
    const began = Date.now()
    const pending = api.getVideoPlayback({ data: { videoId: this.videoId, mode: 'segments',
      initialSeconds: this.initial, nextSeconds: this.next, segmentIndex: index, version: this.version },
      priority, maxAttempts: 1, purpose: priority < 100 ? 'background_prefetch' : 'video_playback',
      silentAuthFailure: true, isStale: () => !this.valid() }).then(result => {
      if (!this.valid()) throw new Error('播放会话已变化')
      if (result.ok && result.ready === false) {
        const error = new Error(result.message || '视频正在准备中')
        if (['queued', 'processing', 'busy'].includes(result.processingState)) error.retryAfter = Math.max(3000, Number(result.retryAfterMilliseconds) || 3000)
        throw error
      }
      const start = Number(result.startMilliseconds) / 1000
      const end = Number(result.endMilliseconds) / 1000
      const actual = Number(result.actualStartMilliseconds) / 1000
      const duration = Number(result.durationMilliseconds) / 1000
      const expected = index ? this.initial + (index - 1) * this.next : 0
      const deadline = began + Number(result.expiresInSeconds) * 1000 - 1000
      if (!result.ok || result.segmentIndex !== index || result.initialSeconds !== this.initial || result.nextSeconds !== this.next ||
          !result.version || !result.cacheKey || ![start, end, actual, duration, deadline].every(Number.isFinite) ||
          start !== expected || actual < 0 || actual > start || end <= start || end > duration || deadline <= Date.now() ||
          (this.version && this.version !== result.version)) throw new Error('视频分段信息不一致，请重新打开视频')
      this.version = result.version
      this.duration = duration
      const record = Object.assign({}, result, { start, end, actual, duration, deadline, index })
      this.records.delete(index)
      this.records.set(index, record)
      while (this.records.size > 32) this.records.delete(this.records.keys().next().value)
      return record
    }).finally(() => this.pending.delete(index))
    this.pending.set(index, pending)
    return pending
  }
  async acquire(index, priority = 100, isCurrent = () => true) {
    const record = await this.descriptor(index, priority)
    const handle = await cache.acquire(this.owner, this.videoId, record, 'video', priority, () => this.valid() && isCurrent())
    if (!this.valid() || !isCurrent()) { handle.release(); throw new Error('播放会话已变化') }
    return { record, handle }
  }
  close() { this.closed = true; this.records.clear() }
}

module.exports = { VideoClipSource }