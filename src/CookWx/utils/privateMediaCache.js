'use strict'
const config = require('./config')
const gateway = require('./cookGateway')

// All callers render these resources through gateway-image. Return a resource
// identity, not eagerly downloaded bytes; that component owns authorization,
// visibility and a cache pin for exactly as long as it displays the image.
function get(mediaId, original = false) {
  if (!gateway.snapshot().connected || !/^[a-zA-Z0-9_-]{1,128}$/.test(mediaId || ''))
    return Promise.reject(new Error('媒体标识无效或连接恢复中'))
  const route = (original ? '/api/videos/file' : '/api/videos/poster') + '?videoId=' + encodeURIComponent(mediaId)
  return Promise.resolve((config.NETWORK_TRANSPORT === 'gateway' ? 'cook://gateway' : config.BASE_URL) + route)
}
function clear() { /* Session changes invalidate leases and release image components; disk LRU is shared. */ }
module.exports = { get, clear }