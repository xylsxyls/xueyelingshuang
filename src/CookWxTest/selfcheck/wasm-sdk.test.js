'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const path = require('node:path')
const crypto = require('node:crypto')
const fs = require('node:fs')
const { readWasm } = require('../../NetGatewayTest/NetGatewayTest/read_wasm')
const { NetPeerRuntime } = require('../../NetGatewayTest/NetGatewayTest/NetInterfaceRuntime')
const project = require('../lib/wasmProject')
const { NetInterfaceMessage } = project.load('network/NetInterfaceMessage')
const { loadAccountRuntime } = project.load('network/AccountRuntime')
const { NetAccountClient } = project.load('network/NetAccountClient')
const A = project.load('cache/AccountProtocol')
const entries = Object.fromEntries(['Account', 'NetPeer'].map(name =>
  [name, path.resolve(project.root(), 'cache', name + 'API.js')]))
const sdkRoot = process.env.COOK_WASM_SDK_ROOT || path.resolve(__dirname, '../../..')

function networkOptions() {
  return { createSocket() { throw new Error('This ABI test must not open a socket') },
    randomSource: async length => Uint8Array.from(crypto.randomBytes(length)),
    moduleOptions: { wasmBinary: readWasm(entries.NetPeer) } }
}

async function moduleFor(name) {
  const factory = require(entries[name])
  assert.ok(factory.sdk.bits === 32 || factory.sdk.bits === 64)
  return factory({ wasmBinary: readWasm(entries[name]) })
}

test('Compress static archive records its own target and content identity', () => {
  const root = sdkRoot
  const target = path.join(root, 'include/Compress')
  const data = JSON.parse(fs.readFileSync(path.join(target, 'CompressWasmSDK.json'), 'utf8'))
  assert.equal(data.kind, 'static')
  assert.ok(data.bits === 32 || data.bits === 64)
  const archive = fs.readFileSync(path.join(root, 'lib', data.archive))
  assert.equal(archive.subarray(0, 8).toString(), '!<arch>\n')
  assert.equal(crypto.createHash('sha256').update(archive).digest('hex'), data.archiveSha256)
  // Wasm publishes no C++ header; any native header is independent (engineering rule 2.26).
  // A separately built dll may coexist; lib validation must not reject its JS or Wasm.
})

test('public Account and complete NetPeer SDK use independent heaps and shared C++ protobuf', async () => {
  const network = await NetPeerRuntime.load(require(entries.NetPeer), networkOptions())
  const account = await require('../lib/accountRuntime').loadAccountForTest(network)
  assert.notEqual(network.module.HEAPU8.buffer, account.module.HEAPU8.buffer)
  assert.equal(network.module._accountClientCreate, undefined)
  assert.equal(account.module._netInterfaceLinkCreate, undefined)
  const client = new NetAccountClient(account, 100)
  const message = new NetInterfaceMessage(network)
  const copy = new NetInterfaceMessage(network)
  try {
    client.setConnection(1)
    copy.parse(client.copyState())
    const authenticated = copy.getValue(0, A.ACCOUNT_FIELD_AUTHENTICATED).bytes
    assert.equal(new DataView(authenticated.buffer, authenticated.byteOffset, authenticated.byteLength).getInt32(0, true), 0)
    message.setCode(7, Uint8Array.from([65, 66]))
    copy.parse(message.encode())
    assert.equal(copy.getCode().code, 7)
    assert.deepEqual(copy.getCode().bytes, Uint8Array.from([65, 66]))
    assert.throws(() => copy.parse(Uint8Array.from([255, 255, 255])))
  } finally { client.dispose(); message.dispose(); copy.dispose(); network.dispose() }
})

test('Account generation and request ordering retain adjacent uint64 values above Number.MAX_SAFE_INTEGER', async () => {
  const network = await NetPeerRuntime.load(require(entries.NetPeer), networkOptions())
  const account = await require('../lib/accountRuntime').loadAccountForTest(network)
  const client = new NetAccountClient(account, 100)
  try {
    client.setConnection(1, 0x200000)
    assert.throws(() => client.setConnection(0, 0x200000), /Account operation failed/)
    client.setConnection(2, 0x200000)
    const operation = A.ACCOUNT_REGISTER_PASSWORD
    assert.ok(client.encode(operation, [1, 0x200000], new Uint8Array(0)).length)
    assert.throws(() => client.encode(operation, [0, 0x200000], new Uint8Array(0)), /Account network payload failed/)
  } finally { client.dispose(); network.dispose() }
})

test('pointer cells use the selected ABI width and reject high address truncation', async () => {
  const { readPointer, writePointer, u64Arguments } = project.load('network/WasmMemory')
  const module = await moduleFor('NetPeer')
  module.wasmBits = require(entries.NetPeer).sdk.bits
  module.wasmBigInt = true
  assert.deepEqual(u64Arguments(module, 1, 0x200000), [9007199254740993n])
  const memory = module._malloc(32)
  try {
    const view = new DataView(module.HEAPU8.buffer)
    view.setUint32(memory + 8, 0xdeadbeef, true)
    writePointer(view, memory, memory + 16, module.wasmBits / 8)
    assert.equal(readPointer(module, memory), memory + 16)
    assert.equal(view.getUint32(memory + 8, true), 0xdeadbeef, 'pointer storage must not overwrite its neighbour')
    if (module.wasmBits === 64) {
      view.setUint32(memory + 4, 1, true)
      assert.throws(() => readPointer(module, memory), /memory range/)
    }
  } finally { module._free(memory) }
})