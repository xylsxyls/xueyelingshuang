'use strict'
const config = require('../../utils/config')
const gateway = require('../../utils/cookGateway')
const cache = require('../../utils/httpMediaCache')
const { VideoClipSource } = require('../../utils/videoClipSource')

// Cook owns the timeline, fetching, prefetch and persistent cache. Native video
// receives local files only, retaining hardware decode without Canvas frame copies.
Component({
  properties: {
    videoId: { type: String, value: '' }, videoUrl: { type: String, value: '' },
    active: { type: Boolean, value: false }, autoplay: { type: Boolean, value: false },
    loop: { type: Boolean, value: true }, index: { type: Number, value: 0 }
  },
  data: { slots: [], current: '', status: '' },
  observers: {
    'videoId, videoUrl': function () { if (this._alive) this.changeSource() },
    'active, autoplay': function () { if (this._alive) this.updatePlayback() }
  },
  lifetimes: {
    ready() {
      this._alive = true
      this._visible = this._visible !== false
      this._generation = 0
      this._serial = 0
      this._slots = new Map()
      this._retired = new Set()
      this._position = 0
      this._duration = 0
      this.changeSource()
      this._unsubscribe = gateway.subscribe(state => {
        if (!this._alive) return
        if (!state.connected || (this._source && !this._source.valid())) this.release()
        else this.updatePlayback()
      })
    },
    detached() { this._alive = false; if (this._unsubscribe) this._unsubscribe(); this.release(false) }
  },
  pageLifetimes: {
    hide() { this._visible = false; if (this._alive) this.release() },
    show() { this._visible = true; if (this._alive) this.updatePlayback() }
  },
  methods: {
    usable() { return this._alive && this._visible && this.properties.active && gateway.snapshot().connected },
    emit(name, detail) { this.triggerEvent(name, Object.assign({ index: this.properties.index }, detail || {})) },
    changeSource() {
      const key = this.properties.videoId
      if (this._sourceKey === key) return
      this._sourceKey = key
      this.release()
      this._position = 0; this._duration = 0; this._metadataSent = false; this._frameSent = false
      this._metrics = { startedAt: Date.now(), waitingCount: 0, firstFrameMs: 0, seekMs: 0 }
      this.updatePlayback()
    },
    updatePlayback() {
      if (!this.usable()) { if (this._source) this.release(); return }
      if (this.properties.autoplay) this.play()
      else this.pause()
    },
    release(render = true) {
      ++this._generation
      this._opening = null; this._loading = null; this._transitioning = false
      clearTimeout(this._seekTimer); this._seekTimer = null
      clearTimeout(this._retryTimer); this._retryTimer = null
      clearTimeout(this._operationTimer); this._operationTimer = null
      this._loading = null; this._prefetch = null; this._wanted = false; this._current = null; this._opening = null; this._transitioning = false
      this._requested = null
      this._frameSent = false; this._metadataSent = false
      if (this._source) this._source.close()
      this._source = null
      const previous = this._slots ? Array.from(this._slots.values()) : []
      previous.forEach(slot => { if (slot.context) slot.context.stop(); this.retire(slot.handle) })
      if (this._slots) this._slots.clear()
      const retiring = this._retired ? Array.from(this._retired) : []
      const release = () => retiring.forEach(handle => this.finishRetired(handle))
      // Retain the pins until node removal, including detachment before the
      // setData callback. Detached release(false) drains the same retired set.
      if (render && this._alive) this.setData({ slots: [], current: '', status: '' }, release)
      else release()
    },
    ensureSource() {
      if (!this._source) this._source = new VideoClipSource(this.properties.videoId)
      return this._source
    },
    command(slot, operation, force = false) {
      if (!slot || !slot.context || (!force && slot.commanded === operation)) return
      slot.commanded = operation
      slot.context[operation]()
    },
    retire(handle) { this._retired.add(handle) },
    finishRetired(handle) { if (this._retired.delete(handle)) handle.release() },
    play() {
      if (!this.usable() || !this.properties.videoId) return
      this._wanted = true
      if (this._seekTimer) return
      if (this._opening) { this.armOpening(this._opening); return }
      if (this._transitioning) {
        if (this._prefetch && this._prefetch === this._prefetchPending) return
        this.load(this._position)
        return
      }
      if (!this._retryNeeded && !this._loading && this._current && this._current.ready && this._current.generation === this._generation) this.command(this._current, 'play')
      else if (!this._loading && !this._retryTimer) this.load(this._position)
    },
    pause() {
      this._wanted = false
      clearTimeout(this._seekTimer); this._seekTimer = null
      clearTimeout(this._retryTimer); this._retryTimer = null
      clearTimeout(this._operationTimer); this._operationTimer = null
      this.command(this._current, 'pause')
    },
    seek(value) {
      if (!this.usable()) return
      const seconds = Math.max(0, Number(value) || 0)
      const target = this._duration ? Math.min(seconds, Math.max(0, this._duration - config.VIDEO_SEEK_END_MARGIN_SECONDS)) : seconds
      this._wanted = true
      this._seekStartedAt = Date.now()
      this._requested = target
      this._position = target
      if (this._current && !this._current.accepted && this._current.generation === this._generation &&
          Math.abs(this._current.position - target) < 0.001) return
      // Even a seek inside the current clip gets a fresh node token. Late native
      // callbacks from the previous seek cannot acknowledge the new position.
      ++this._generation
      this._opening = null; this._loading = null; this._transitioning = false
      clearTimeout(this._seekTimer)
      this.command(this._current, 'pause')
      this._seekTimer = setTimeout(() => { this._seekTimer = null; if (this.usable() && this._wanted) this.load(target) }, config.VIDEO_SEEK_PLAY_DELAY_MS)
    },
    async load(position) {
      if (!this.usable()) return
      this._retryNeeded = false
      this._opening = null
      this._transitioning = false
      const source = this.ensureSource()
      const generation = ++this._generation
      clearTimeout(this._retryTimer); this._retryTimer = null
      clearTimeout(this._operationTimer); this._operationTimer = null
      this._prefetch = null
      this.dropStaged()
      this.command(this._current, 'pause')
      this.setData({ status: '正在准备本地片段…' })
      const pending = source.acquire(source.indexAt(position), 100, () => this.usable() && generation === this._generation)
      this._loading = pending
      try {
        const clip = await pending
        if (!this.usable() || generation !== this._generation) { clip.handle.release(); return }
        this._duration = clip.record.duration
        this._prepareStarted = 0
        this.install(clip, position, generation, true)
      } catch (error) {
        if (!this.usable() || generation !== this._generation) return
        if (error.retryAfter && this._wanted) {
          this._prepareStarted = this._prepareStarted || Date.now()
          if (Date.now() - this._prepareStarted < config.VIDEO_PROCESSING_TIMEOUT_MS) {
            this.setData({ status: '视频准备中，请稍候…' })
            this._retryTimer = setTimeout(() => { this._retryTimer = null; if (this.usable() && generation === this._generation && this._wanted) this.load(position) },
              Math.min(config.VIDEO_PROCESSING_POLL_MAX_MS, error.retryAfter))
            return
          }
        }
        this.fail(error)
      } finally { if (this._loading === pending) this._loading = null }
    },
    renderSlots(callback) {
      const slots = Array.from(this._slots.values()).map(slot => ({ id: slot.id, path: slot.handle.path,
        initial: Math.max(0, slot.position - slot.record.actual) }))
      this.setData({ slots, current: this._current ? this._current.id : '' }, callback)
    },
    dropStaged() {
      const removed = []
      this._slots.forEach(slot => {
        if (slot !== this._current) { if (slot.context) slot.context.stop(); this._slots.delete(slot.id); removed.push(slot); this.retire(slot.handle) }
      })
      if (removed.length) this.renderSlots(() => removed.forEach(slot => this.finishRetired(slot.handle)))
    },
    install(clip, position, generation, activate) {
      if (!this.usable() || generation !== this._generation) { clip.handle.release(); return }
      const id = 'clip' + (++this._serial)
      const slot = Object.assign(clip, { id, generation, position, ready: false, activate, accepted: false })
      this._slots.set(id, slot)
      if (activate) this._opening = slot
      this.renderSlots(() => {
        if (!this._slots.has(id) || !this.usable()) return
        slot.context = wx.createVideoContext(id, this)
        if (slot.ready) this.readySlot(slot)
      })
      if (activate) this.armOpening(slot)
    },
    armOpening(slot) {
      clearTimeout(this._operationTimer)
      if (!this._wanted) return
      this._operationTimer = setTimeout(() => {
        if (this.usable() && this._wanted && slot.generation === this._generation && !slot.accepted)
          this.fail(new Error('本地视频解码超时，点击重试'))
      }, config.VIDEO_DECODER_OPERATION_TIMEOUT_MS)
    },
    accepts(event) {
      const slot = this._slots.get(String(event.currentTarget.dataset.token || ''))
      return this.usable() && slot && slot.generation === this._generation ? slot : null
    },
    onMetadata(event) {
      const slot = this.accepts(event)
      if (!slot) return
      slot.ready = true
      this.readySlot(slot)
    },
    readySlot(slot) {
      if (!slot.context || !slot.ready || slot.initialized || !this._slots.has(slot.id)) return
      // The node already received the clip-relative initial-time when mounted.
      slot.initialized = true
      if (slot.activate) this.activateSlot(slot)
    },
    activateSlot(slot) {
      if (!this.usable() || !slot.context || !slot.ready || slot.generation !== this._generation) return
      const previous = this._current
      if (previous && previous !== slot) { this.command(previous, 'stop'); this.retire(previous.handle) }
      this._current = slot
      this._prefetch = null
      this._opening = null
      this._transitioning = false
      slot.activate = true
      if (previous && previous !== slot) this._slots.delete(previous.id)
      this.renderSlots(() => {
        if (previous && previous !== slot) this.finishRetired(previous.handle)
        if (!this.usable() || this._current !== slot) return
        if (!this._metadataSent) {
          this._metadataSent = true
          this.emit('loadedmetadata', { duration: this._duration })
        }
        if (slot.generation === this._generation && this._wanted) this.command(slot, 'play')
      })
    },
    prefetch() {
      const slot = this._current
      if (!slot || !this._wanted || this._prefetch || slot.record.end >= this._duration || this._slots.size > 1) return
      const generation = this._generation
      const pending = this._source.acquire(slot.record.index + 1, 10, () => this.usable() && this._wanted && generation === this._generation)
      this._prefetch = pending
      this._prefetchPending = pending
      pending.then(clip => {
        if (!this.usable() || generation !== this._generation || !this._wanted || this._slots.size > 1) { clip.handle.release(); return }
        this.install(clip, clip.record.start, generation, this._transitioning)
      }, error => {
        // Prefetch failures do not stop a playable local clip or trigger retries on every timeupdate.
        if (generation === this._generation) {
          this._prefetchError = error.message
          if (this._transitioning && this._wanted) this.load(slot.record.end)
        }
      }).finally(() => {
        if (this._prefetchPending === pending) this._prefetchPending = null
      })
      // Keep the completed marker for this clip; switching/seek resets it.
    },
    advance() {
      const slot = this._current
      if (!slot || this._loading || this._transitioning) return
      this._transitioning = true
      this.command(slot, 'pause')
      if (slot.record.end >= this._duration - config.VIDEO_CLIP_BOUNDARY_SECONDS) {
        this._position = this._duration
        this.emit('ended')
        if (!this.usable() || this._current !== slot) return
        if (this.properties.loop && this._wanted) { this._position = 0; this.load(0) }
        else { this._wanted = false; this.emit('pause') }
        return
      }
      const next = Array.from(this._slots.values()).find(item => item.record.index === slot.record.index + 1)
      this._position = slot.record.end
      if (!next && this._prefetch && this._prefetch === this._prefetchPending) {
        this.emit('waiting')
        return
      }
      this._prefetch = null
      if (next && next.ready) this.activateSlot(next)
      else if (next) { next.activate = true; this._opening = next; this.armOpening(next); this.setData({ status: '正在衔接下一片段…' }) }
      else { this.emit('waiting'); this.load(this._position) }
    },
    onTime(event) {
      const slot = this.accepts(event)
      if (!slot || slot !== this._current) return
      const actual = slot.record.actual + Math.max(0, Number(event.detail.currentTime) || 0)
      if (!slot.accepted) {
        // A fresh local clip starts at its first frame. A busy device can deliver its
        // first timeupdate late; only a nonzero initial seek needs position confirmation.
        const seeksWithinClip = slot.position > slot.record.actual + 0.001
        if ((seeksWithinClip && Math.abs(actual - slot.position) > 0.75) || actual > slot.record.end + 0.75) return
        slot.accepted = true
        clearTimeout(this._operationTimer); this._operationTimer = null
        this.setData({ status: '' })
        if (this._requested !== null && this._requested !== undefined) {
          this._metrics.seekMs = Date.now() - this._seekStartedAt
          const requested = this._requested
          this._requested = null
          this.emit('seekcomplete', { generation: this._generation, position: actual, requestedPosition: requested, playing: this._wanted, backend: 'local-segments' })
        }
      }
      if (!this.usable() || slot !== this._current || slot.generation !== this._generation) return
      this._position = Math.min(slot.record.end, actual)
      this.emit('timeupdate', { currentTime: this._position, duration: this._duration })
      if (!this.usable() || slot !== this._current || slot.generation !== this._generation) return
      if (!this._frameSent) {
        this._frameSent = true
        if (this._metrics) this._metrics.firstFrameMs = Date.now() - this._metrics.startedAt
        this.emit('canplay')
        if (!this.usable() || slot !== this._current || slot.generation !== this._generation) return
        this.emit('frame', { backend: 'local-segments' })
      }
      if (!this.usable() || slot !== this._current || slot.generation !== this._generation) return
      const trigger = slot.record.index === 0 ? config.VIDEO_CACHE_INITIAL_PREFETCH_AT_SECONDS : slot.record.end - config.VIDEO_CACHE_PREFETCH_LEAD_SECONDS
      if (actual >= trigger) this.prefetch()
      if (this._wanted && actual >= slot.record.end - config.VIDEO_CLIP_BOUNDARY_SECONDS) this.advance()
    },
    onPlay(event) {
      const slot = this.accepts(event)
      if (!slot || slot !== this._current) return
      if (!this._wanted) { this.command(slot, 'pause', true); return }
      if (!slot.playReported) { slot.playReported = true; this.emit('play') }
    },
    onPause(event) {
      const slot = this.accepts(event)
      if (!slot || slot !== this._current || this._transitioning || this._loading || !slot.accepted) return
      slot.commanded = 'pause'
      if (slot.playReported) {
        slot.playReported = false
        this._wanted = false
        this.emit('pause')
      }
    },
    onEnded(event) { const slot = this.accepts(event); if (slot && slot === this._current && this._wanted) this.advance() },
    onWaiting(event) { const slot = this.accepts(event); if (slot && slot === this._current) this.emit('waiting') },
    onError(event) {
      const slot = this.accepts(event)
      if (!slot) return
      if (slot === this._current || slot.activate) this.fail(new Error('本地视频解码失败，请重新打开视频'))
      else this.dropStaged()
    },
    fail(error) {
      this._retryNeeded = true
      this._opening = null
      this.pause()
      if (error.errorCode === 'VIDEO_VERSION_CHANGED') {
        if (this._source) this._source.close()
        this._source = null; this._position = 0; this._metadataSent = false
      }
      clearTimeout(this._operationTimer); this._operationTimer = null
      this._prefetch = null
      this.dropStaged()
      this.setData({ status: error.message || '视频加载失败，点击重试' })
      this.emit('pause')
      this.emit('error', { message: error.message || '视频加载失败' })
    },
    onTap() { this.emit('playertap') },
    currentPosition() { return this._position || 0 },
    resourceSnapshot() {
      return Object.assign({}, this._metrics, { active: this.usable(), backend: 'local-segments',
        decoders: this._slots ? this._slots.size : 0, position: this._position, duration: this._duration,
        cache: cache.snapshot(), prefetchError: this._prefetchError || '' })
    }
  }
})
