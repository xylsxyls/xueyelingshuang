'use strict'

// NetWxClient owns all protocol work. Only its JS scheduling policy changes:
// poll promptly for submissions/connection/draining, and yield while idle.
function scheduleGateway(transport, options = {}) {
  const { setTimer = setTimeout, clearTimer = clearTimeout, hasWork = () => false } = options
  let pumping = false
  let scheduledDelay = 0
  const stats = { polls: 0, idlePolls: 0 }
  transport.schedulePump = function () {
    if (this.released) return
    const busy = !pumping || !this.started || this.connectPromise || this.disposed || this.callbacks.size > 0 || hasWork()
    const delay = busy ? 5 : 100
    if (this.timer !== null) {
      if (scheduledDelay <= delay) return
      clearTimer(this.timer)
    }
    scheduledDelay = delay
    this.timer = setTimer(() => {
      this.timer = null
      ++stats.polls
      if (delay === 100) ++stats.idlePolls
      pumping = true
      try { this.pump() } finally { pumping = false }
    }, delay)
  }
  transport.pumpSnapshot = () => Object.assign({}, stats, { scheduledDelayMs: transport.timer === null ? 0 : scheduledDelay })
  return transport
}

module.exports = { scheduleGateway }