'use strict'

const { CookGatewayClient, invalidState } = require('./cookGatewayClient')
const { loadWxRuntime, createWxClient } = require('../network/NetWxClient')
const factory = require('../cache/NetSenderAPI')
const wireFactory = require('../cache/CookWire')
const accountFactory = require('../cache/AccountAPI')
const { loadWxModule, loadWxAccountRuntime } = require('../network/AccountRuntime')
const settings = require('../network/connectionConfig')
const { CookConnectionRecovery } = require('./cookConnectionRecovery')
const { createRuntimeLoader } = require('./gatewayRuntime')
const { createGatewayPlatform } = require('./gatewayPlatform')
const { scheduleGateway } = require('./gatewayPump')

let platform = null
function host() { if (!platform) platform = createGatewayPlatform(wx); return platform }
const runtimes = createRuntimeLoader(async () => {
  const runtime = await loadWxRuntime(factory, '/cache/' + factory.sdk.wasm + '.br', host())
  try {
    runtime.cookWire = await loadWxModule(wireFactory, '/cache/CookWire.wasm.br')
    runtime.cookWire.wasmBits = factory.sdk.bits
    return runtime
  } catch (error) {
    if (typeof runtime.dispose === 'function') runtime.dispose()
    throw error
  }
},
  runtime => loadWxAccountRuntime(accountFactory, '/cache/' + accountFactory.sdk.wasm + '.br', runtime))

let client = null
let loading = null
let recovery = null
let foreground = true
let networkAvailable = true
let state = invalidState()
const listeners = new Set()

function publish(next) {
  state = next
  const app = typeof getApp === 'function' ? getApp() : null
  if (app && app.globalData) {
    app.globalData.userCategory = next.userCategory
    app.globalData.userCategoryText = next.userCategoryText
    app.globalData.token = next.sessionMarker
    if (!next.userId && !(next.recovering && app.globalData.userId === next.cacheOwner)) {
      app.globalData.userId = ''
      app.globalData.account = null
    }
    if (next.userId) {
      app.globalData.userId = next.userId
      app.globalData.account = Object.assign({}, app.globalData.account || {}, {
        userId: next.userId, account: next.login, userCategory: next.userCategory,
        userCategoryText: next.userCategoryText, vipUntil: next.vipUntil, vipLevel: next.vipLevel, phone: next.phone, phoneDisplay: next.phoneDisplay,
        phoneBound: next.phoneBound, bindPhoneRequired: next.bindPhoneRequired, passwordChangeRequired: next.passwordChangeRequired
      })
    }
  }
  listeners.forEach(callback => {
    try { callback(state) } catch (error) {
      require('./debugLog').warn('GATEWAY', 'PAGE_STATE_LISTENER_FAILED', { message: String(error.message || error).slice(0, 160) })
    }
  })
}

async function getClient() {
  if (client) return client
  if (!loading) loading = runtimes.load().then(({ runtime, accountRuntime }) => {
    client = new CookGatewayClient({ runtime, accountRuntime, product: settings.product,
      transport: settings, createTransport: options => scheduleGateway(createWxClient(runtime, options, host()),
        { hasWork: () => !!(client && client.files && client.files.active.size) }),
      clock: () => host().getPerformance().now(), onState: publish,
      onDiagnostic: (event, detail) => require('./debugLog').warn('GATEWAY', event, detail) })
    recovery = new CookConnectionRecovery(client, { onError: detail => require('./debugLog').warn('GATEWAY', 'RECOVERY_RETRY', detail) })
    recovery.setForeground(foreground)
    recovery.setAvailable(networkAvailable)
    return client
  }).catch(error => { loading = null; publish(invalidState()); throw error })
  return loading
}

function snapshot() { return state }
function resourceSnapshot() {
  const network = client && client.network
  const files = client && client.files
  return Object.assign(runtimes.snapshot(), { clock: platform ? platform.getPerformance().snapshot() : null,
    pump: network && network.pumpSnapshot ? network.pumpSnapshot() : null, identityListeners: listeners.size,
    pendingRequests: network && network.callbacks ? network.callbacks.size : 0,
    activeFiles: files ? files.active.size : 0, queuedFiles: files ? files.queue.length : 0 })
}
function hasSession() { return !!(client && client.hasIdentity && client.snapshot().connected) }
// This only permits an online recheck; it must never grant an offline identity.
function canRestoreSession() { return !!(client && !client.closed && client.hasIdentity) }
function scopeMarker() { return client && client.hasIdentity ? client.lastSessionMarker || state.sessionMarker : '' }
function subscribe(callback) { listeners.add(callback); callback(state); return () => listeners.delete(callback) }
function disconnect() { foreground = false; if (recovery) recovery.setForeground(false); if (client) client.disconnect(); else publish(invalidState()) }
function setForeground(value) { foreground = !!value; if (recovery) recovery.setForeground(foreground) }
function resume() { setForeground(true) }
function setNetworkAvailable(value) {
  networkAvailable = !!value
  if (recovery) recovery.setAvailable(networkAvailable)
  if (!networkAvailable && client) client.disconnect()
}
function forget() { if (client) client.forget(); else publish(invalidState()) }

// 与wx.request相同的回调形状，实际网络全部使用网关TCP和共享协议核心。
function request(options) {
  let cancelled = false
  let pending = null
  getClient().then(value => {
    if (cancelled) throw new Error('请求已取消')
    return value.request(Object.assign({}, options, { headers: options.header,
      isCancelled: () => cancelled, onPending: task => { pending = task; if (cancelled) task.cancel() } }))
  }).then(result => { if (!cancelled && options.success) options.success(result) }, error => {
    if (!cancelled && options.fail) options.fail({ errMsg: error.message, accountResult: error.accountResult, code: error.code, status: error.status })
  })
  return { abort() { cancelled = true; if (pending) pending.cancel() } }
}

async function signIn(login, password, nickname, register) {
  const value = await getClient()
  return value.signIn(login, password, nickname, register)
}

async function logout() {
  if (!client) { forget(); return { ok: true } }
  return client.logout()
}

function downloadFile(options) {
  let pending = null
  let cancelled = false
  const headers = new Set()
  const progress = new Set()
  getClient().then(value => {
    if (cancelled) throw new Error('文件传输已取消')
    pending = value.files.download(options, event => headers.forEach(callback => callback(event)),
      event => progress.forEach(callback => callback(event)))
    return pending
  }).then(result => {
    if (options.success) options.success(result)
    if (options.complete) options.complete(result)
  }, error => {
    const result = { errMsg: error.message }
    if (options.fail) options.fail(result)
    if (options.complete) options.complete(result)
  })
  return { abort() { cancelled = true; if (pending) pending.abort() },
    onHeadersReceived(callback) { headers.add(callback) }, offHeadersReceived(callback) { headers.delete(callback) },
    onProgressUpdate(callback) { progress.add(callback) }, offProgressUpdate(callback) { progress.delete(callback) } }
}

async function uploadFile(filePath, uploadId, size, onProgress) {
  const value = await getClient()
  return value.files.upload(filePath, uploadId, size, event => {
    if (onProgress) onProgress(event.progress)
  })
}

module.exports = { getClient, snapshot, resourceSnapshot, hasSession, canRestoreSession, scopeMarker, subscribe, request, signIn, logout, disconnect, forget,
  resume, setForeground, setNetworkAvailable, downloadFile, uploadFile }
