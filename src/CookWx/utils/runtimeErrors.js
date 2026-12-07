'use strict'
const debugLog = require('./debugLog')
let scriptRegistered = false
let rejectionRegistered = false
let recording = false

function safeMessage(reason) {
  const message = typeof reason === 'string' ? reason : reason && (reason.stack || reason.message || reason.errMsg) || String(reason)
  return String(message).slice(0, 3000)
    .replace(/\b(password|authorization|token|ticket|secret)["']?\s*[:=]\s*(?:"[^"]*"|'[^']*'|[^\s&,;]+)/gi, '$1=[redacted]')
    .replace(/\/(audio|video)\/[a-f0-9]{64}/gi, '/$1/[capability]')
}

function record(event, reason) {
  if (recording) return
  recording = true
  try {
    let pages = []
    try { if (typeof getCurrentPages === 'function') pages = getCurrentPages() || [] } catch (_) {}
    const current = pages[pages.length - 1]
    debugLog.error('APP_RUNTIME', event, { route: current && current.route || '', error: safeMessage(reason) })
    debugLog.flush()
  } catch (_) {
    // Error reporting must not throw another exception over the original one.
  } finally { recording = false }
}

// Register before loading Account/Wasm modules so their startup failures can
// enter the same exported log. Keep the platform's original error reporting.
function install(platform) {
  if (!platform) return
  if (!scriptRegistered && typeof platform.onError === 'function') {
    platform.onError(reason => record('SCRIPT_ERROR', reason))
    scriptRegistered = true
  }
  if (!rejectionRegistered && typeof platform.onUnhandledRejection === 'function') {
    platform.onUnhandledRejection(event => record('UNHANDLED_REJECTION', event && event.reason))
    rejectionRegistered = true
  }
}

function onAppError(reason) { if (!scriptRegistered) record('SCRIPT_ERROR', reason) }
function onAppRejection(event) { if (!rejectionRegistered) record('UNHANDLED_REJECTION', event && event.reason) }
module.exports = { install, onAppError, onAppRejection }