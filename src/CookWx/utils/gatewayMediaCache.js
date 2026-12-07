'use strict'

const gateway = require('./cookGateway')
const cache = require('./httpMediaCache')
const config = require('./config')
const leases = new Map()
let scope = ''

function isGatewayMedia(value) {
  return /^(cook:\/\/gateway)?\/api\/(videos\/(poster|file)|users\/avatar)(?:\?|$)/.test(String(value || ''))
}
async function acquire(url, isCurrent = () => true) {
  if (!isGatewayMedia(url)) {
    if (/^https?:\/\//i.test(String(url || ''))) throw new Error('图片必须使用服务端授权地址')
    return { path: url, release() {} }
  }
  const state = gateway.snapshot()
  if (!state.connected) throw new Error('连接恢复中，请稍后重试')
  const owner = state.userId
  const marker = state.sessionMarker
  if (scope !== marker) { leases.clear(); scope = marker }
  let entry = leases.get(url)
  if (!entry || entry.expires <= Date.now()) {
    if (leases.size >= 64) {
      for (const [key, item] of leases) { if (!item.pending) { leases.delete(key); break } }
      if (leases.size >= 64) throw new Error('图片授权队列繁忙')
    }
    entry = { pending: true, expires: Infinity }
    const requestedAt = Date.now()
    entry.promise = require('./api').getImageLease(url).then(result => {
      entry.pending = false
      entry.expires = requestedAt + Math.min(config.MEDIA_LEASE_REUSE_MS, Math.max(0, Number(result.expiresInSeconds) * 1000 - 1000))
      if (!result.ok || !Number.isFinite(entry.expires) || entry.expires <= Date.now()) throw new Error('图片授权已过期')
      return result
    }).catch(error => { if (leases.get(url) === entry) leases.delete(url); throw error })
    leases.set(url, entry)
  }
  const lease = await entry.promise
  if (gateway.snapshot().sessionMarker !== marker || !gateway.snapshot().connected) throw new Error('图片授权状态已变化')
  const handle = await cache.acquire(owner, url, lease, 'image', 50, () => isCurrent() && gateway.snapshot().connected && gateway.snapshot().sessionMarker === marker)
  if (gateway.snapshot().sessionMarker !== marker || !gateway.snapshot().connected) { handle.release(); throw new Error('图片授权状态已变化') }
  return handle
}
function prefetch(options) {
  let cancelled = false
  acquire(options.url, () => !cancelled).then(handle => {
    handle.release()
    if (cancelled) return
    const result = { statusCode: 200, tempFilePath: handle.path }
    if (options.success) options.success(result)
    if (options.complete) options.complete(result)
  }, error => {
    if (cancelled) return
    const result = { errMsg: error.message }
    if (options.fail) options.fail(result)
    if (options.complete) options.complete(result)
  })
  return { abort() { cancelled = true } }
}
gateway.subscribe(state => { if (scope !== state.sessionMarker) { leases.clear(); scope = state.sessionMarker || '' } })
module.exports = { acquire, isGatewayMedia, prefetch }