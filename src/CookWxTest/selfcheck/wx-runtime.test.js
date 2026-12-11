'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const crypto = require('node:crypto')
const { performance } = require('node:perf_hooks')
const project = require('../lib/wasmProject')

// Real application loaders and compiled SDK. This host restriction models the
// reported failure; it is deliberately not labelled as an official WX run.
function host(t, failFirstLoad = false) {
  const native = WebAssembly
  const loads = [], tables = []
  let rejected = false, dynamicAttempts = 0
  const originalError = new Error('controlled packaged-file load failure')
  const rejectDynamic = () => {
    dynamicAttempts++
    throw new TypeError('WXWebAssembly.Module: only support file type .wasm or .wasm.br')
  }
  const api = Object.create(native)
  api.Function = undefined
  api.Module = api.compile = api.compileStreaming = api.instantiateStreaming = rejectDynamic
  api.instantiate = async (file, imports) => {
    if (typeof file !== 'string' || !/^\/cache\/[A-Za-z]+d?\.wasm\.br$/.test(file)) return rejectDynamic()
    loads.push(file)
    if (failFirstLoad && !rejected) { rejected = true; throw originalError }
    const bytes = require('node:zlib').brotliDecompressSync(fs.readFileSync(path.join(project.root(), file.slice(1))))
    const result = await native.instantiate(bytes, imports)
    const table = Object.values(result.instance.exports).find(value => value instanceof native.Table)
    if (table) tables.push(table)
    return result
  }
  const wx = {
    getPerformance: () => performance,
    getRandomValues({ length, success }) {
      queueMicrotask(() => success({ randomValues: Uint8Array.from(crypto.randomBytes(length)).buffer }))
    },
    createTCPSocket() { throw new Error('Runtime initialization must not connect to a server') }
  }
  const previous = Object.getOwnPropertyDescriptor(globalThis, 'WXWebAssembly')
  globalThis.WXWebAssembly = api
  t.after(() => {
    if (previous) Object.defineProperty(globalThis, 'WXWebAssembly', previous)
    else delete globalThis.WXWebAssembly
    assert.equal(dynamicAttempts, 0, 'the application must never request dynamic Wasm compilation')
  })
  return { wx, loads, tables, originalError }
}

async function loadPair(fixture) {
  const peer = project.load('cache/NetSenderAPI')
  const account = project.load('cache/AccountAPI')
  const runtime = await project.load('network/NetWxClient').loadWxRuntime(peer, '/cache/' + peer.sdk.wasm + '.br', fixture.wx)
  runtime.cookWire = await project.load('network/AccountRuntime').loadWxModule(project.load('cache/CookWire'), '/cache/CookWire.wasm.br')
  runtime.cookWire.wasmBits = peer.sdk.bits
  const accountRuntime = await project.load('network/AccountRuntime').loadWxAccountRuntime(account,
    '/cache/' + account.sdk.wasm + '.br', runtime)
  return { runtime, accountRuntime }
}

test('Cook WeChat loaders initialize both real modules through packaged paths and register Sender callbacks', async t => {
  const fixture = host(t)
  const { runtime, accountRuntime } = await loadPair(fixture)
  assert.notEqual(runtime.module.HEAPU8.buffer, accountRuntime.module.HEAPU8.buffer)
  assert.equal(runtime.module.wasmBits, project.load('cache/NetPeerAPI').sdk.bits)
  const listener = { onSessionReady() {}, onSessionResult() {}, onSessionFrame() { return true }, onSessionClosed() {} }
  const senders = [runtime.createSender(listener), runtime.createSender(listener)]
  const lengths = fixture.tables.map(table => table.length)
  try {
    for (let cycle = 0; cycle < 50; cycle++) {
      for (const sender of senders) assert.equal(sender.prepareGateway(), 0)
      assert.equal(runtime.clients, 2)
      for (const sender of senders) sender.releaseGateway()
      assert.equal(runtime.clients, 0)
    }
    assert.deepEqual(fixture.tables.map(table => table.length), lengths)
    const { NetAccountClient } = project.load('network/NetAccountClient')
    const { NetInterfaceMessage } = project.load('network/NetInterfaceMessage')
    const protocol = project.load('cache/AccountProtocol')
    const client = new NetAccountClient(accountRuntime, 100)
    const message = new NetInterfaceMessage(runtime)
    try {
      client.setConnection(1, 0x200000)
      message.parse(client.copyState())
      const bytes = message.getValue(0, protocol.ACCOUNT_FIELD_AUTHENTICATED).bytes
      assert.equal(new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength).getInt32(0, true), 0)
    } finally { client.dispose(); message.dispose() }
  } finally { for (const sender of senders) sender.releaseGateway() }
  assert.deepEqual(fixture.loads, ['/cache/' + project.load('cache/NetPeerAPI').sdk.wasm + '.br',
    '/cache/CookWire.wasm.br', '/cache/' + project.load('cache/AccountAPI').sdk.wasm + '.br'])
})

test('Cook login bootstrap keeps a failed SDK start single-flight without allocating more Wasm heaps', async t => {
  const fixture = host(t, true)
  const file = path.join(project.root(), 'utils/cookGateway.js')
  const app = { globalData: {} }
  const sandbox = { module: { exports: {} }, wx: fixture.wx, getApp: () => app,
    require(name) { return require(path.resolve(path.dirname(file), name)) } }
  vm.runInNewContext(fs.readFileSync(file, 'utf8'), sandbox, { filename: file })
  const gateway = sandbox.module.exports
  const first = await Promise.allSettled([gateway.getClient(), gateway.getClient()])
  for (const outcome of first) { assert.equal(outcome.status, 'rejected'); assert.equal(outcome.reason, fixture.originalError) }
  assert.equal(gateway.snapshot().connected, false)
  assert.equal(gateway.snapshot().userCategory, 'invalid')
  for (let retry = 0; retry < 10; retry++) await assert.rejects(gateway.getClient(), error => error === fixture.originalError)
  assert.equal(fixture.loads.filter(file => file.includes('NetPeer')).length, 1)
  assert.equal(fixture.loads.filter(file => file.includes('Account')).length, 0)
  assert.equal(gateway.resourceSnapshot().networkInstances, 0)
})
