const STORAGE_KEY = 'cook_debug_logs'
const MAX_LOGS = 500
const RUN_ID = Date.now().toString(36) + '_' + Math.random().toString(36).slice(2, 8)
let memoryLogs = null
let flushTimer = null
let writing = false
let revision = 0
let persisted = 0

function nowText() {
  const date = new Date()
  const pad = (value, length) => String(value).padStart(length, '0')
  return `${pad(date.getHours(), 2)}:${pad(date.getMinutes(), 2)}:${pad(date.getSeconds(), 2)}.${pad(date.getMilliseconds(), 3)}`
}

function safeDetail(detail) {
  if (detail === undefined || detail === null) return ''
  if (typeof detail === 'string') return detail.slice(0, 4096)
  try {
    return JSON.stringify(detail).slice(0, 4096)
  } catch (err) {
    return String(detail)
  }
}

function readLogs() {
  if (memoryLogs !== null) return memoryLogs.slice()
  try {
    const logs = typeof wx !== 'undefined' && wx.getStorageSync(STORAGE_KEY)
    memoryLogs = Array.isArray(logs) ? logs.slice(-MAX_LOGS) : []
  } catch (err) {
    memoryLogs = []
  }
  return memoryLogs.slice()
}

function writeLogs(logs) {
  memoryLogs = logs.slice(-MAX_LOGS)
  ++revision
  scheduleFlush()
}

function scheduleFlush() {
  if (flushTimer !== null || writing) return
  flushTimer = setTimeout(flush, 1000)
  if (flushTimer && flushTimer.unref) flushTimer.unref()
}

// Batch asynchronous persistence. Request and playback callbacks only append
// to bounded memory, without synchronous disk writes on the JS thread.
function flush() {
  clearTimeout(flushTimer)
  flushTimer = null
  if (writing || revision === persisted || typeof wx === 'undefined' || typeof wx.setStorage !== 'function') return
  const accepted = revision
  writing = true
  try {
    wx.setStorage({ key: STORAGE_KEY, data: readLogs(), success() { persisted = accepted },
      complete() { writing = false; if (revision !== accepted) scheduleFlush() } })
  } catch (_) { writing = false }
}

function push(level, tag, message, detail) {
  const entry = {
    timestamp: Date.now(),
    runId: RUN_ID,
    time: nowText(),
    level,
    tag: tag || 'APP',
    message: message || '',
    detail: safeDetail(detail)
  }
  const logs = readLogs()
  logs.push(entry)
  writeLogs(logs)

  const text = `[CookLog][${entry.time}][${entry.level}][${entry.tag}] ${entry.message}`
  if (level === 'ERROR' && console.error) {
    console.error(text, entry.detail)
  } else if (level === 'WARN' && console.warn) {
    console.warn(text, entry.detail)
  }
}

function info(tag, message, detail) {
  push('INFO', tag, message, detail)
}

function warn(tag, message, detail) {
  push('WARN', tag, message, detail)
}

function error(tag, message, detail) {
  push('ERROR', tag, message, detail)
}

function clear() {
  memoryLogs = []
  ++revision
  flush()
}

function readCurrentLogs() {
  return readLogs().filter(entry => entry.runId === RUN_ID)
}

module.exports = {
  STORAGE_KEY,
  info,
  warn,
  error,
  readLogs,
  readCurrentLogs,
  clear,
  flush
}