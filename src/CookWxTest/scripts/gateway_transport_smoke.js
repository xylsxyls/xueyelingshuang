'use strict'
const fs = require('node:fs')
const path = require('node:path')
const net = require('node:net')
const crypto = require('node:crypto')
const assert = require('node:assert/strict')
const { performance } = require('node:perf_hooks')
const { loadConfig } = require('../lib/config')
const { TestEnvironment, portFree } = require('../lib/environment')
const { until } = require('../lib/wait')
const { hashFile } = require('../lib/report')
const { TcpSocketHost } = require('../../NetGatewayTest/NetGatewayTest/service_gateway_process_test')
const { NetPeerRuntime } = require('../../NetGatewayTest/NetGatewayTest/NetInterfaceRuntime')
const { readWasm } = require('../../NetGatewayTest/NetGatewayTest/read_wasm')
const project = require('../lib/wasmProject')
const { CookGatewayClient } = project.load('utils/cookGatewayClient')
const { NetInterfaceMessage } = project.load('network/NetInterfaceMessage')
const { loadAccountRuntime } = project.load('network/AccountRuntime')
const V = project.load('utils/cookGatewayValues')
const P = project.load('utils/cookGatewayProtocol')

async function freePort() {
  const server = net.createServer()
  await new Promise((resolve, reject) => { server.once('error', reject); server.listen(0, '127.0.0.1', resolve) })
  const port = server.address().port
  await new Promise(resolve => server.close(resolve))
  return port
}

async function main() {
  const root = path.resolve(__dirname, '../../..')
  const args = {}
  for (const value of process.argv.slice(2)) {
    const match = /^(--bin|--output|--gateway-test-host)=(.+)$/.exec(value)
    assert.ok(match && !Object.hasOwn(args, match[1]), 'Use --bin= --output= --gateway-test-host=')
    args[match[1]] = path.resolve(match[2])
  }
  assert.ok(args['--bin'] && args['--output'] && args['--gateway-test-host'], 'All three options are required')
  assert.equal(path.basename(args['--gateway-test-host']), 'NetGatewayTestNode.exe', 'Use the isolated test gateway, never another production Manager')
  const output = args['--output']
  const relative = path.relative(path.join(root, 'src/temp'), output)
  assert.ok(relative && !relative.startsWith('..') && !path.isAbsolute(relative), 'Report must be owned under src/temp')
  assert.equal(fs.existsSync(output), false, 'Use a new report directory')
  fs.mkdirSync(output, { recursive: true })
  const runId = 'gateway-transport-' + Date.now() + '-' + process.pid
  const report = { runId, state: 'running', environment: {}, cases: [], events: [],
    boundary: 'Actual generated Wasm/TCP/TLS/ProcessWork/Cook tasks. No AccountServer, authenticated business or media playback acceptance.' }
  const reporter = { runId, directory: output, report,
    event(message) { report.events.push(message); this.save(); console.log(message) },
    save() { fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify(report, null, 2)) } }
  const record = async (id, name, work) => {
    const item = { id, name, state: 'running' }; report.cases.push(item); reporter.save()
    const began = performance.now()
    try { await work(); item.state = 'passed'; console.log('PASS ' + id + ' ' + name) }
    catch (error) { item.state = 'failed'; item.error = String(error.stack || error); throw error }
    finally { item.elapsedMs = Math.round(performance.now() - began); reporter.save() }
  }
  const ports = []
  while (ports.length < 5) { const port = await freePort(); if (!ports.includes(port)) ports.push(port) }
  const gatewayStop = path.join(output, 'gateway.stop'), cookStop = path.join(output, 'cook.stop')
  const config = { ...loadConfig(), serverRoot: args['--bin'], serverExecutable: '', voiceProvider: 'disabled',
    networkTransport: 'gateway', uniqueProject: true, automationPort: ports[0], serverPort: ports[1],
    mysqlPort: ports[2], redisPort: ports[3], videoHttpPort: ports[4], serverArguments: [] }
  const environment = new TestEnvironment(config, reporter, new AbortController().signal)
  const clients = [], owners = []
  let runtime, gateway
  const ready = async (child, name, pattern) => until(() => {
    if (child.spawnError || child.exitCode !== null) throw Object.assign(new Error(name + ' exited; inspect its log'), { fatal: true })
    const file = path.join(output, name + '.log')
    return pattern.exec(fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : '')
  }, name + ' readiness', 30000)
  const envelope = uri => {
    const message = new NetInterfaceMessage(runtime)
    try { V.setText(message, P.METHOD, 'GET'); V.setText(message, P.URI, uri); V.setText(message, P.HEADERS, '{}'); return message.encode() }
    finally { message.dispose() }
  }
  try {
    reporter.save()
    environment.prepare()
    fs.appendFileSync(path.join(environment.serverPath, 'CookServer.ini'), '\r\n[VideoOptimize]\r\nEnabled=false\r\n')
    gateway = environment.spawn('transport-gateway', args['--gateway-test-host'], ['--protocol=3', '--listen=127.0.0.1', '--port=0',
      '--identity-directory=' + path.join(output, 'gateway-identity'), '--stop-file=' + gatewayStop, '--run-for-ms=180000'])
    const gatewayReady = await ready(gateway, 'transport-gateway', /GATEWAY_READY port=(\d+) pid=(\d+)/)
    const cookArguments = stop => ['--gateway', '--legacy-http', '--protocol=3', '--gateway-pid=' + gateway.pid,
      '--stop-file=' + stop, '--run-for-ms=180000']
    config.serverArguments = cookArguments(cookStop)
    await environment.startBackend()
    const cook = environment.children.find(item => item.name === 'cook-server').child
    await ready(cook, 'cook-server', /COOK_GATEWAY_READY endpoint=(\d+)/)
    const modulePath = path.join(project.root(), 'cache/NetPeerAPI.js')
    runtime = await NetPeerRuntime.load(require(modulePath), { createSocket: () => new TcpSocketHost(),
      randomSource: async size => Uint8Array.from(crypto.randomBytes(size)), moduleOptions: { wasmBinary: readWasm(modulePath) } })
    const accountPath = path.join(project.root(), 'cache/AccountAPI.js')
    const accountRuntime = await loadAccountRuntime(require(accountPath), runtime, { wasmBinary: readWasm(accountPath) })
    report.environment.bits = require(modulePath).sdk.bits
    report.environment.peerSha256 = hashFile(path.join(project.root(), 'cache', require(modulePath).sdk.wasm))
    report.environment.gatewaySha256 = hashFile(args['--gateway-test-host'])
    const createClient = () => {
      const client = new CookGatewayClient({ runtime, accountRuntime, product: 100, clock: () => performance.now(), transport: {
        protocol: 3, address: '127.0.0.1', port: Number(gatewayReady[1]), platform: 3, serviceId: 100,
        deviceId: Uint8Array.from(crypto.randomBytes(16)), clock: () => performance.now() } })
      clients.push(client)
      return client
    }
    const first = createClient(), second = createClient()
    await record(720, 'anonymous health reaches actual Cook Task through the new gateway', async () => {
      for (const client of clients) {
        const response = await client.request({ url: '/api/health' })
        assert.equal(response.statusCode, 200); assert.equal(response.data.ok, true)
        assert.equal(client.snapshot().connected, false); assert.equal(client.hasIdentity, false)
      }
      const log = fs.readFileSync(path.join(output, 'cook-server.log'), 'utf8')
      assert.match(log, /COOK_VIDEO_HTTP_READY .* authorization=unavailable/)
    })
    await record(721, 'two clients retain independent associations under eight concurrent reads each', async () => {
      await Promise.all(clients.flatMap(client => Array.from({ length: 8 }, async () => {
        const response = await client.request({ url: '/api/health' })
        assert.equal(response.statusCode, 200); assert.equal(response.data.ok, true)
      })))
      assert.ok(clients.every(client => client.network.callbacks.size === 0 && !client.snapshot().connected))
    })
    await record(722, 'cancel settles once and leaves the real connection usable', async () => {
      const pending = first.network.request(100, P.REQUEST, envelope('/api/health'), 5000)
      const rejected = assert.rejects(pending, error => error.code === -10 && error.status === 4)
      pending.cancel(); await rejected
      assert.equal((await first.request({ url: '/api/health' })).statusCode, 200)
      assert.equal(first.network.callbacks.size, 0)
    })
    await record(725, 'missing Account never turns protected business into authenticated success', async () => {
      await assert.rejects(first.network.request(100, P.REQUEST, envelope('/api/auth/session'), 1500), error => error.code < 0)
      assert.equal(first.hasIdentity, false); assert.equal(first.snapshot().userCategory, 'invalid')
      assert.equal((await first.request({ url: '/api/health' })).statusCode, 200)
    })
    const restartedStop = path.join(output, 'cook-restarted.stop')
    let restarted
    await record(723, 'owned Cook and HTTP close then reconnect through a new service generation', async () => {
      const generations = clients.map(client => client.connection.slice())
      fs.writeFileSync(cookStop, '')
      await environment.completed(cook, 15000)
      await until(() => clients.every(client => !client.network || !client.network.ready), 'old service generation closes', 10000)
      await portFree(config.videoHttpPort)
      restarted = environment.spawn('cook-restarted', environment.serverExecutablePath, cookArguments(restartedStop))
      await ready(restarted, 'cook-restarted', /COOK_GATEWAY_READY endpoint=(\d+)/)
      for (let index = 0; index < clients.length; index++) {
        const client = clients[index]
        await client.ensureConnected()
        assert.equal((await client.request({ url: '/api/health' })).statusCode, 200)
        assert.notDeepEqual(client.connection, generations[index])
        assert.equal(client.snapshot().connected, false)
      }
    })
    await record(724, 'abnormal parent exit removes only its owned media process and listener', async () => {
      const match = /COOK_VIDEO_HTTP_READY port=\d+ pid=(\d+)/.exec(fs.readFileSync(path.join(output, 'cook-restarted.log'), 'utf8'))
      assert.ok(match)
      const mediaPid = Number(match[1])
      restarted.kill()
      await until(() => restarted.exitCode !== null || restarted.signalCode !== null, 'owned parent exits', 10000)
      await until(() => { try { process.kill(mediaPid, 0); return false } catch (error) { if (error.code === 'ESRCH') return true; throw error } }, 'owned media exits', 10000)
      await portFree(config.videoHttpPort)
    })
    report.state = 'passed'
    report.pending = ['Account login/VIP/business integration', 'Current HTTP media authorization and playback', 'WeChat GUI/phone/HTTPS/Linux']
  } catch (error) {
    report.state = 'failed'; report.error = String(error.stack || error); throw error
  } finally {
    for (const client of clients) { if (client.network) owners.push(client.network); client.dispose() }
    let cleanupError
    try {
      if (owners.length) await until(() => owners.every(owner => owner.released), 'Wasm clients release', 10000)
      if (runtime) runtime.dispose()
    } catch (error) { cleanupError = error }
    try {
      if (gateway && gateway.exitCode === null) fs.writeFileSync(gatewayStop, '')
      await environment.stop()
      assert.ok(environment.children.every(item => item.child.exitCode !== null || item.child.signalCode !== null || item.child.spawnError),
        'Every owned child must actually exit')
    } catch (error) { cleanupError = cleanupError || error }
    if (cleanupError) { report.state = 'failed'; report.cleanupError = String(cleanupError.stack || cleanupError) }
    report.finishedAt = new Date().toISOString(); reporter.save()
    if (cleanupError) throw cleanupError
  }
  console.log(JSON.stringify({ state: report.state, bits: report.environment.bits, cases: report.cases.length, report: path.join(output, 'result.json') }))
}

main().catch(error => { console.error(error.stack || error); process.exitCode = 1 })