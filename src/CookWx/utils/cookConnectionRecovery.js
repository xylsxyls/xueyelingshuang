'use strict'
const A = require('../cache/AccountProtocol')

// The transport already owns authenticated PING/PONG and its short reconnect
// window. This coordinator restores Account after that window has expired;
// it never resends an accepted Cook operation or grants an offline identity.
class CookConnectionRecovery {
  constructor(client, options = {}) {
    this.client = client
    this.options = options
    this.foreground = true
    this.available = true
    this.timer = null
    this.pending = false
    this.attempts = 0
    this.stopped = false
    this.unsubscribe = client.subscribe(state => {
      if (state.connected) { this.cancel(); this.attempts = 0 }
      else this.schedule()
    })
  }
  eligible() {
    return !this.stopped && this.foreground && this.available && !this.client.closed &&
      this.client.hasIdentity && !this.client.snapshot().connected
  }
  cancel() {
    ;(this.options.clearTimeout || clearTimeout)(this.timer)
    this.timer = null
  }
  schedule() {
    if (!this.eligible()) { this.cancel(); return }
    if (this.timer !== null || this.pending) return
    const delay = Math.min(30000, 1000 * Math.pow(2, Math.min(5, this.attempts++)))
    this.timer = (this.options.setTimeout || setTimeout)(() => {
      this.timer = null
      this.restore()
    }, delay)
  }
  async restore() {
    if (!this.eligible() || this.pending) return
    this.pending = true
    try {
      await this.client.ensureConnected()
      if (this.eligible()) await this.client.accountRequest(A.ACCOUNT_REFRESH_SESSION, new Uint8Array(0), 10000)
    } catch (error) {
      if (this.options.onError) this.options.onError({ code: error.code, accountResult: error.accountResult,
        message: String(error.message || '连接恢复失败').slice(0, 160) })
    } finally {
      this.pending = false
      this.schedule()
    }
  }
  setForeground(value) { this.foreground = !!value; if (value) this.schedule(); else this.cancel() }
  setAvailable(value) { this.available = !!value; if (value) this.schedule(); else this.cancel() }
  stop() { this.stopped = true; this.cancel(); if (this.unsubscribe) this.unsubscribe(); this.unsubscribe = null }
}
module.exports = { CookConnectionRecovery }