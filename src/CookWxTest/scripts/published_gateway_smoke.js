'use strict'
const { TcpSocketHost } = require('../../NetGatewayTest/NetGatewayTest/service_gateway_process_test')
const loadAccountForTest = require('../../NetGatewayTest/NetGatewayTest/read_wasm').loadAccountForTest

// 两个正式目录的搬移、启动脚本、CA配套、旧账号迁移及重启持久身份验证。
const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const assert = require('node:assert/strict')
const { performance } = require('node:perf_hooks')
const { loadConfig } = require('../lib/config')
const { TestEnvironment, copyDirectory } = require('../lib/environment')
const { TestHttpClient } = require('../lib/http')
const { until } = require('../lib/wait')
const { NetInterfaceRuntime } = require('../lib/wasmProject').load('network/NetInterfaceRuntime')
const { CookGatewayClient } = require('../lib/wasmProject').load('utils/cookGatewayClient')
const { RealTcpAdapter } = require('../../NetGatewayTest/NetGatewayTest/tls_interop_test')

async function main() {
  const root = path.resolve(__dirname, '../../..')
  const stamp = new Date().toISOString().replace(/[:.]/g, '-') + '-' + process.pid
  const directory = path.join(root, 'src/temp/CookWxTest/reports/T7-portable-gateway', stamp)
  fs.mkdirSync(directory, { recursive: true })
  const report = { runId: stamp, events: [], pass: false }
  const reporter = { runId: 'portable-' + stamp, directory, report,
    event(message) { report.events.push(message); console.log(message) },
    save() { fs.writeFileSync(path.join(directory, 'result.json'), JSON.stringify(report, null, 2)) } }
  const legacyStop = path.join(directory, 'legacy.stop')
  const config = Object.assign({}, loadConfig(), { serverRoot: path.join(root, 'common/CookServer'),
    voiceProvider: 'disabled', networkTransport: 'gateway', serverArguments: ['--stop-file=' + legacyStop] })
  const environment = new TestEnvironment(config, reporter, new AbortController().signal)
  let client
  try {
    environment.prepare()
    await environment.startBackend()
    const fixture = { login: 'portable_' + crypto.randomBytes(6).toString('hex'), password: crypto.randomBytes(16).toString('hex') }
    const registered = await new TestHttpClient(config.serverPort).json('/api/auth/register', {
      body: { account: fixture.login, password: fixture.password, nickname: 'Portable Gateway' }
    })
    fixture.userId = registered.account.userId
    const legacy = environment.children.find(item => item.name === 'cook-server').child
    fs.writeFileSync(legacyStop, 'stop')
    await environment.completed(legacy, 30000)
    const movedGateway = path.join(environment.root, 'NetServerManager')
    fs.mkdirSync(movedGateway)
    for (const entry of fs.readdirSync(path.join(root, 'common/NetServerManager'), { withFileTypes: true })) {
      if (entry.isFile() && /\.(exe|dll)$/i.test(entry.name)) fs.copyFileSync(path.join(root, 'common/NetServerManager', entry.name), path.join(movedGateway, entry.name))
    }
    copyDirectory(path.join(root, 'common/NetServerManager/gateway'), path.join(movedGateway, 'gateway'))
    copyDirectory(path.join(root, 'common/CookServer/gateway-tools'), path.join(environment.serverPath, 'gateway-tools'))
    for (const name of ['run_server_gateway.py', 'start_gateway.ps1']) fs.copyFileSync(path.join(root, 'common/CookServer', name), path.join(environment.serverPath, name))
    const settings = JSON.parse(fs.readFileSync(path.join(movedGateway, 'gateway/connection.json'), 'utf8'))
    const port = 15213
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
    const publishedCa = fs.readFileSync(path.join(movedGateway, 'gateway/ca.crt'), 'ascii')
    assert.equal(publishedCa, require('../lib/wasmProject').load('network/connectionConfig').authorityPem)
    for (let round = 0; round < 2; ++round) {
      const name = 'published-runner-' + round
      const runnerArguments = ['--gateway-dir=' + movedGateway, '--listen=127.0.0.1', '--port=' + port, '--run-for-seconds=12']
      const runner = round === 0
        ? environment.spawn(name, path.join(environment.serverPath, 'gateway-tools/python/python.exe'), [
          path.join(environment.serverPath, 'run_server_gateway.py'), ...runnerArguments])
        : environment.spawn(name, process.env.SystemRoot + '/System32/WindowsPowerShell/v1.0/powershell.exe', [
          '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', path.join(environment.serverPath, 'start_gateway.ps1'), ...runnerArguments])
      await until(() => {
        if (runner.spawnError || runner.exitCode != null) throw new Error('Published runner exited; see ' + name + '.log')
        return fs.readFileSync(path.join(directory, name + '.log'), 'utf8').includes('COOK_SERVER_GATEWAY_READY port=')
      }, 'portable published runner startup', 90000)
      client = new CookGatewayClient({ runtime, accountRuntime, product: 100, clock: () => performance.now(), transport: {
        address: '127.0.0.1', port, hostname: settings.hostname, authorityPem: publishedCa,
        platform: 3, deviceId: Uint8Array.from(crypto.randomBytes(16)), createSocket: () => new RealTcpAdapter(), clock: () => performance.now()
      } })
      assert.equal(client.snapshot().userCategory, 'invalid')
      const login = await client.signIn(fixture.login, fixture.password, '', false)
      assert.equal(login.account.userId, fixture.userId)
      assert.equal(login.account.userCategory, 'normal')
      assert.equal(login.account.vipLevel, 0)
      assert.equal((await client.request({ url: '/api/recipes', data: { scope: 'catalog' } })).data.ok, true)
      client.dispose()
      client = null
      await environment.completed(runner, 45000)
      assert.equal(fs.existsSync(path.join(environment.serverPath, 'gateway-data/runner.lock')), false)
      reporter.event(round ? 'PASS published restart retains UID and VIP0' : 'PASS relocated published directories start and migrate old UID without VIP')
    }
    report.pass = true
    reporter.save()
  } finally {
    if (client) client.dispose()
    await environment.stop()
    reporter.save()
    console.log('Report: ' + directory)
  }
}

main().catch(error => { console.error(error.stack); process.exitCode = 1 })