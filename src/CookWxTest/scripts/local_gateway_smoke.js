'use strict'
const { TcpSocketHost } = require('../../NetGatewayTest/NetGatewayTest/service_gateway_process_test')
const loadAccountForTest = require('../../NetGatewayTest/NetGatewayTest/read_wasm').loadAccountForTest

// 检查本地启动入口及重启保留身份，密码只写在本地私有凭据目录。
const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const assert = require('node:assert/strict')
const { performance } = require('node:perf_hooks')
const { NetInterfaceRuntime } = require('../lib/wasmProject').load('network/NetInterfaceRuntime')
const { CookGatewayClient } = require('../lib/wasmProject').load('utils/cookGatewayClient')
const { RealTcpAdapter } = require('../../NetGatewayTest/NetGatewayTest/tls_interop_test')
const { createFileSystem } = require('../lib/gatewayFileSystem')
const settings = require('../lib/wasmProject').load('network/connectionConfig')

async function main() {
  const root = path.resolve(__dirname, '../../..')
  const argumentsList = process.argv.slice(2)
  const directories = argumentsList.filter(value => value.startsWith('--data-dir='))
  if (directories.length > 1 || argumentsList.some(value => value !== '--media' && !value.startsWith('--data-dir=')) ||
      directories.some(value => !value.slice('--data-dir='.length))) throw new Error('Use --data-dir=<owned directory> and/or --media')
  const owned = directories.length ? path.resolve(root, directories[0].slice('--data-dir='.length)) :
    path.join(root, 'common/CookServer/local-gateway')
  const owner = JSON.parse(fs.readFileSync(path.join(owned, 'local-gateway.owner.json'), 'utf8'))
  assert.equal(owner.owner, 'CookLocalGateway')
  assert.equal(path.resolve(owner.path), owned)
  const file = path.join(owned, 'credentials/smoke-account.json')
  const previous = fs.existsSync(file) ? JSON.parse(fs.readFileSync(file, 'utf8')) : null
  const fixture = previous || { login: 'local_smoke_' + crypto.randomBytes(5).toString('hex'), password: crypto.randomBytes(16).toString('hex') }
  const runtime = await NetInterfaceRuntime.load(require('../lib/wasmProject').load('network/NetInterfaceAPI'), { createSocket: () => new TcpSocketHost(),
    randomSource: async size => Uint8Array.from(crypto.randomBytes(size)), moduleOptions: {
      instantiateWasm(imports, receive) {
        const module = new WebAssembly.Module(require('../../NetGatewayTest/NetGatewayTest/read_wasm').readWasm(path.join(root, 'include/NetPeer/NetPeerAPI.js')))
        const instance = new WebAssembly.Instance(module, imports)
        receive(instance, module)
        return instance.exports
      }
    }
  })
  const accountRuntime = await loadAccountForTest(runtime)
  const client = new CookGatewayClient({ runtime, accountRuntime, product: 100, clock: () => performance.now(),
    fileSystem: createFileSystem(), fileRoot: path.join(owned, 'smoke-media'), transport: {
    ...settings, platform: 3, deviceId: Uint8Array.from(crypto.randomBytes(16)), createSocket: () => new RealTcpAdapter(), clock: () => performance.now()
  } })
  try {
    assert.equal(client.snapshot().userCategory, 'invalid')
    const result = await client.signIn(fixture.login, fixture.password, 'Local Smoke', !previous)
    assert.equal(result.account.userCategory, 'normal')
    assert.equal(result.account.vipLevel, 0)
    if (previous) assert.equal(result.account.userId, previous.userId)
    else {
      fixture.userId = result.account.userId
      fs.writeFileSync(file, JSON.stringify(fixture), { flag: 'wx', mode: 0o600 })
    }
    assert.equal((await client.request({ url: '/api/recipes', data: { scope: 'catalog' } })).data.ok, true)
    if (argumentsList.includes('--media')) {
      const segment = await client.files.download({ url: 'cook://gateway/api/videos/segment?videoId=cook_000001&startSeconds=0&durationSeconds=3', timeout: 30000 })
      const poster = await client.files.download({ url: 'cook://gateway/api/videos/poster?videoId=cook_000001', timeout: 30000 })
      assert.ok(fs.statSync(segment.filePath).size > 1024)
      assert.ok(fs.statSync(poster.filePath).size > 1024)
      assert.equal(fs.readFileSync(segment.filePath).subarray(4, 8).toString('ascii'), 'ftyp')
      assert.equal(fs.readFileSync(poster.filePath).subarray(0, 2).toString('hex'), 'ffd8')
      console.log('LOCAL_GATEWAY_MEDIA_SMOKE PASS bytes=' + fs.statSync(segment.filePath).size +
        ' sha256=' + crypto.createHash('sha256').update(fs.readFileSync(segment.filePath)).digest('hex'))
    }
    console.log(previous ? 'LOCAL_GATEWAY_RESTART_SMOKE PASS' : 'LOCAL_GATEWAY_FIRST_SMOKE PASS')
  } finally { client.dispose() }
}

main().catch(error => { console.error(error.message); process.exitCode = 1 })