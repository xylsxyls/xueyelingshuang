'use strict'

// WXPerformance.now is a host bridge call, not a cheap JavaScript clock on
// every WeChat runtime. Wasm's clock_time_get can call it many times per poll.
// Advance in JS at millisecond precision; consult the original monotonic
// source when a wall-clock jump or a long suspension needs recalibration.
function createClock(referenceNow, wallNow = Date.now) {
  const origin = referenceNow()
  let wall = wallNow()
  let elapsed = 0
  let nativeReads = 1
  let fault = null
  if (!Number.isFinite(origin) || !Number.isFinite(wall)) throw new Error('网络计时器不可用，请重启小程序')
  return Object.freeze({
    now() {
      if (fault) throw fault
      const nextWall = wallNow()
      const delta = nextWall - wall
      if (!Number.isFinite(nextWall)) { fault = new Error('网络计时器不可用，请重启小程序'); throw fault }
      if (delta < 0 || delta > 1000) {
        const reference = referenceNow() - origin
        ++nativeReads
        // Never lengthen an identity lease by accepting a backwards clock.
        if (!Number.isFinite(reference) || reference < elapsed) { fault = new Error('网络计时器发生异常，请重启小程序'); throw fault }
        elapsed = reference
      } else elapsed += delta
      wall = nextWall
      return elapsed
    },
    snapshot() { return { mode: 'js-monotonic', nativeReads } }
  })
}

function createGatewayPlatform(platform) {
  const reference = platform.getPerformance()
  const clock = createClock(reference.now.bind(reference))
  return Object.freeze({
    getPerformance: () => clock,
    getRandomValues: options => platform.getRandomValues(options),
    createTCPSocket: () => platform.createTCPSocket(),
    getStorageSync: key => platform.getStorageSync(key),
    setStorageSync: (key, value) => platform.setStorageSync(key, value)
  })
}

module.exports = { createClock, createGatewayPlatform }