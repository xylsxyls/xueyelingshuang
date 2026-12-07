const config = require('../../utils/config')
const gateway = require('../../utils/cookGateway')
const media = require('../../utils/gatewayMediaCache')

Component({
  options: { styleIsolation: 'apply-shared' },
  properties: {
    src: { type: String, value: '', observer: 'resolveSource' },
    mode: { type: String, value: 'scaleToFill' },
    lazyLoad: { type: Boolean, value: false, observer: 'watchVisibility' },
    showMenuByLongpress: { type: Boolean, value: false }
  },
  data: { resolvedSource: '' },
  lifetimes: {
    attached() {
      this.alive = true
      this.retired = new Set()
      this.pageVisible = this.pageVisible !== false
      this.visible = !this.properties.lazyLoad
      this.unsubscribe = gateway.subscribe(state => {
        if (media.isGatewayMedia(this.properties.src)) {
          if (!state.connected) {
            this.generation = (this.generation || 0) + 1
            this.resolving = false
            if (!state.recovering) this.clearImage()
          } else if (this.owner !== state.userId || (!this.data.resolvedSource && !this.resolving)) this.resolveSource()
        }
      })
      this.resolveSource()
    },
    ready() { this.watchVisibility() },
    detached() { if (this.retired) { this.retired.forEach(handle => handle.release()); this.retired.clear() } this.releaseImage(); this.alive = false; this.generation = (this.generation || 0) + 1; if (this.unsubscribe) this.unsubscribe(); if (this.visibilityObserver) this.visibilityObserver.disconnect() }
  },
  pageLifetimes: {
    hide() {
      this.pageVisible = false
      if (!this.alive) return
      this.visible = false
      this.generation = (this.generation || 0) + 1
      this.resolving = false
      if (this.visibilityObserver) this.visibilityObserver.disconnect()
      this.visibilityObserver = null
      this.clearImage()
    },
    show() {
      this.pageVisible = true
      if (this.alive) this.watchVisibility()
    }
  },
  methods: {
    releaseImage() { if (this.imageHandle) this.imageHandle.release(); this.imageHandle = null },
    clearImage() { const previous = this.imageHandle; this.imageHandle = null; if (previous) this.retired.add(previous); this.setData({ resolvedSource: '' }, () => { if (previous) { previous.release(); this.retired.delete(previous) } }) },
    watchVisibility() {
      if (!this.alive || !this.pageVisible) return
      if (this.visibilityObserver) this.visibilityObserver.disconnect()
      this.visibilityObserver = null
      if (!this.properties.lazyLoad || typeof this.createIntersectionObserver !== 'function') {
        this.visible = true
        this.resolveSource()
        return
      }
      this.visibilityObserver = this.createIntersectionObserver({ thresholds: [0], nativeMode: true })
      this.visibilityObserver.relativeToViewport({ top: 120, bottom: 120 }).observe('.image-anchor', event => {
        if (!this.alive || !this.pageVisible) return
        if (event.intersectionRatio <= 0) {
          if (!this.visible) return
          this.visible = false
          this.generation = (this.generation || 0) + 1
          this.resolving = false
          // Release the decoded image, retaining the bounded file cache.
          this.clearImage()
          return
        }
        if (this.visible && (this.data.resolvedSource || this.resolving)) return
        this.visible = true
        this.resolveSource()
      })
    },
    resolveSource() {
      if (!this.alive || !this.pageVisible || !this.visible) return
      const src = this.properties.src
      const generation = this.generation = (this.generation || 0) + 1
      this.owner = gateway.snapshot().userId
      this.resolving = true
      this.loaded = false
      if (!src) { this.resolving = false; this.clearImage(); return }
      if (config.NETWORK_TRANSPORT !== 'gateway') { this.resolving = false; this.setData({ resolvedSource: src }); return }
      this.clearImage()
      media.acquire(src, () => this.alive && this.pageVisible && this.visible && this.generation === generation).then(handle => {
        if (!this.alive || this.generation !== generation) { handle.release(); return }
        this.resolving = false
        this.releaseImage()
        this.imageHandle = handle
        this.setData({ resolvedSource: handle.path })
      }, error => {
        if (this.generation === generation) this.resolving = false
        if (this.alive && this.generation === generation && gateway.snapshot().connected)
          this.triggerEvent('error', { errMsg: error.message })
      })
    },
    imageLoaded(event) { this.loaded = true; this.triggerEvent('load', event.detail) },
    imageFailed(event) { this.loaded = false; this.triggerEvent('error', event.detail) }
  }
})