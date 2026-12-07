'use strict'
const loadAccountForTest = require('../lib/accountRuntime').loadAccountForTest

// Real Cook/Account business + isolated databases + production Wasm/TCP. No simulator claim.
const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const assert = require('node:assert/strict')
const { performance } = require('node:perf_hooks')
const { loadConfig } = require('../lib/config')
const { TestEnvironment } = require('../lib/environment')
const { until } = require('../lib/wait')
const { NetInterfaceRuntime } = require('../lib/wasmProject').load('network/NetInterfaceRuntime')
const { CookGatewayClient } = require('../lib/wasmProject').load('utils/cookGatewayClient')
const { TcpSocketHost } = require('../../NetGatewayTest/NetGatewayTest/service_gateway_process_test')
const { createFileSystem } = require('../lib/gatewayFileSystem')
const A = require('../lib/wasmProject').load('cache/AccountProtocol')

async function main() {
  const options = {}
  let media = false
  let splitNode = false
  let failover = false
  let wechat = false
  let voice = false
  let video = false
  let videoProbeOnly = false
  let noDelay = false
  let httpVideo = false
  let threading = false
  let reliability = false
  let performanceReview = false
  let vip = false
  let recovery = false
  for (const argument of process.argv.slice(2)) {
    if (argument === '--media' && !media) { media = true; continue }
    if (argument === '--http-video' && !httpVideo) { httpVideo = true; continue }
    if (argument === '--threading' && !threading) { threading = true; continue }
    if (argument === '--reliability' && !reliability) { reliability = true; continue }
    if (argument === '--performance' && !performanceReview) { performanceReview = true; continue }
    if (argument === '--vip' && !vip) { vip = true; continue }
    if (argument === '--recovery' && !recovery) { recovery = true; continue }
    if (argument === '--tcp-nodelay' && !noDelay) { noDelay = true; continue }
    if (argument === '--split-node' && !splitNode) { splitNode = true; continue }
    if (argument === '--failover' && !failover) { failover = true; splitNode = true; continue }
    if (argument === '--wechat' && !wechat) { wechat = true; continue }
    if (argument === '--voice' && !voice) { voice = true; continue }
    if (argument === '--video' && !video) { video = true; wechat = true; continue }
    if (argument === '--video-probe' && !video) { video = true; videoProbeOnly = true; wechat = true; continue }
    const split = argument.indexOf('=')
    const key = argument.slice(0, split)
    assert.ok(split > 0 && ['--bin', '--output', '--server-port', '--mysql-port', '--redis-port', '--gateway-test-host'].includes(key) &&
      !Object.hasOwn(options, key), 'Unknown/repeated option')
    options[key] = argument.slice(split + 1)
  }
  assert.ok(options['--bin'] && options['--output'], 'Use --bin=<private binaries> --output=<fresh report directory>')
  assert.ok(!wechat || !failover, 'Run official WeChat and intentional entry termination as separate basic batches')
  assert.ok(!threading || !httpVideo && !wechat && !voice && !failover, 'Controlled threading is a separate isolated batch')
  const binaries = path.resolve(options['--bin'])
  const gatewayExecutable = options['--gateway-test-host'] ? path.resolve(options['--gateway-test-host']) : path.join(binaries, 'NetServerManager1.2.exe')
  assert.ok(!options['--gateway-test-host'] || path.basename(gatewayExecutable) === 'NetGatewayTestNode.exe',
    'Multi-instance fixtures must use the explicitly built NetGatewayTestNode, never a renamed production gateway')
  assert.ok(!splitNode || options['--gateway-test-host'], 'Same-machine mesh requires --gateway-test-host=<NetGatewayTestNode.exe>')
  const output = path.resolve(options['--output'])
  const ports = {}
  for (const [option, setting] of [['--server-port', 'serverPort'], ['--mysql-port', 'mysqlPort'], ['--redis-port', 'redisPort']]) {
    if (!Object.hasOwn(options, option)) continue
    assert.ok(/^\d+$/.test(options[option]) && Number(options[option]) >= 1024 && Number(options[option]) <= 65535,
      'Invalid isolated port: ' + option)
    ports[setting] = Number(options[option])
  }
  assert.ok(!fs.existsSync(output), 'Use a fresh owned report directory')
  fs.mkdirSync(output, { recursive: true })
  const runId = 'v3-smoke-' + Date.now() + '-' + process.pid
  const report = { runId, host: 'Production CookWx client + Wasm, Node native TCP callback host; not WeChat GUI', cases: [], events: [] }
  const reporter = { runId, directory: output, report,
    event(message) { report.events.push(message); console.log(message) },
    save() { fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify(report, null, 2)) } }
  const legacyStop = path.join(output, 'legacy.stop')
  const defaults = loadConfig()
  let automationPort = defaults.automationPort
  if (wechat) {
    const listener = require('node:net').createServer()
    await new Promise((resolve, reject) => { listener.once('error', reject); listener.listen(0, '127.0.0.1', resolve) })
    automationPort = listener.address().port
    await new Promise(resolve => listener.close(resolve))
  }
  const config = Object.assign({}, defaults, ports, { serverRoot: binaries, serverExecutable: '', voiceProvider: voice ? 'windows_sapi' : 'disabled',
    serverTestExecutable: path.join(binaries, 'CookServerTest1.1.exe'),
    networkTransport: 'gateway', uniqueProject: true, automationPort,
    gatewayOnly: process.env.COOK_RUN_LEGACY_TESTS !== '1',
    videoProbeOnly, videoMetrics: video, collectConsole: wechat && !vip,
    serverArguments: ['--http-only', '--stop-file=' + legacyStop, '--run-for-ms=' + (httpVideo ? 1500000 : 180000)] })
  assert.equal(new Set([config.serverPort, config.mysqlPort, config.redisPort, config.automationPort]).size, 4, 'Isolated ports must differ')
  const environment = new TestEnvironment(config, reporter, new AbortController().signal)
  let client
  let replacement
  let readinessClient
  let threadingControl
  const ready = async (child, name, pattern) => {
    let match
    await until(() => {
      if (child.spawnError || child.exitCode != null) throw new Error(name + ' exited; inspect owned process log')
      const file = path.join(output, name + '.log')
      match = pattern.exec(fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : '')
      return !!match
    }, name + ' ready', 30000)
    return match
  }
  try {
    environment.prepare()
    if (reliability) {
      const ini = path.join(environment.serverPath, 'CookServer.ini')
      fs.writeFileSync(ini, fs.readFileSync(ini, 'utf8').replace('ArchiveOldLog=false', 'ArchiveOldLog=true'))
    }
    if (process.env.COOK_TEST_PREPARED_MEDIA) {
      const prepared = path.resolve(process.env.COOK_TEST_PREPARED_MEDIA)
      const ownedRoot = config.tempRoot + path.sep
      assert.ok(prepared.startsWith(ownedRoot), 'Prepared media fixtures must belong to an earlier isolated CookWxTest batch')
      const destination = path.join(environment.resourcePath, 'data/video-playback')
      fs.mkdirSync(destination, { recursive: true })
      const files = fs.readdirSync(prepared).filter(name => /^[0-9a-f]{64}\.mp4$/.test(name))
      assert.ok(files.length > 0, 'Missing completely encoded fixture')
      for (const file of files) {
        const source = path.join(prepared, file)
        assert.ok(!fs.lstatSync(source).isSymbolicLink())
        fs.copyFileSync(source, path.join(destination, file))
      }
      report.preparedPlaybackFixture = { source: prepared, files,
        boundary: 'Previously encoded artifact reused; this batch validates adoption/playback, not first encode latency' }
    }
    if (threading) threadingControl = require('../../CookServerTest/CookServerTest/gateway_threading_test').configure(environment.serverPath, output)
    await environment.startBackend()
    if (httpVideo && process.env.COOK_RUN_LEGACY_TESTS === "1") {
      await environment.runServerTests(true, new AbortController().signal)
      report.cases.push({ name: 'CookServerTest executable functional + concurrent regression including native HTTP video', pass: true })
    }
    const legacy = environment.children.find(item => item.name === 'cook-server')
    if (legacy) {
      fs.writeFileSync(legacyStop, '')
      await environment.completed(legacy.child, 30000)
    }
    const gateway = environment.spawn('gateway-v3', gatewayExecutable, [
      '--protocol=3', '--listen=127.0.0.1', '--port=0', '--identity-directory=' + path.join(output, 'gateway-identity'),
      '--stop-file=' + path.join(output, 'gateway.stop'), '--run-for-ms=' + (httpVideo ? 1500000 : 180000)])
    const gatewayReady = await ready(gateway, 'gateway-v3', /GATEWAY_READY port=(\d+) pid=(\d+)/)
    let accountGateway = gateway
    let accountPort = Number(gatewayReady[1])
    if (splitNode) {
      accountGateway = environment.spawn('account-gateway-v3', gatewayExecutable, [
        '--protocol=3', '--listen=127.0.0.1', '--port=0', '--identity-directory=' + path.join(output, 'account-gateway-identity'),
        '--seeds=127.0.0.1:' + gatewayReady[1], '--stop-file=' + path.join(output, 'account-gateway.stop'), '--run-for-ms=180000'])
      const accountReady = await ready(accountGateway, 'account-gateway-v3', /GATEWAY_READY port=(\d+) pid=(\d+)/)
      accountPort = Number(accountReady[1])
    }
    const accountConfig = path.join(output, 'AccountServer.ini')
    fs.writeFileSync(accountConfig, `[MySQL]\nHost=127.0.0.1\nPort=${config.mysqlPort}\nUser=root\nPassword=\nDatabase=account_gateway_test\n`)
    const account = environment.spawn('account-v3', path.join(binaries, 'AccountServer1.1.exe'), [
      '--protocol=3', '--database=' + accountConfig, '--gateway-pid=' + accountGateway.pid,
      '--math-vip=1', '--stop-file=' + path.join(output, 'account.stop'), '--run-for-ms=' + (httpVideo ? 1500000 : 180000)])
    await ready(account, 'account-v3', /ACCOUNT_READY endpoint=/)
    const cook = environment.spawn('cook-v3', environment.serverExecutablePath, ['--gateway', '--protocol=3',
      '--gateway-pid=' + gateway.pid, '--product=100', '--stop-file=' + path.join(output, 'cook.stop'), '--run-for-ms=' + (httpVideo ? 1500000 : 180000)])
    let secondaryCook
    const modulePath = path.join(process.env.COOK_WASM_SDK_ROOT || path.resolve(__dirname, '../../..'), 'include/NetPeer/NetPeerAPI.js')
    let recoveryFault
    const runtime = await NetInterfaceRuntime.load(require(modulePath), {
      createSocket: () => {
        const socket = new TcpSocketHost()
        const register = socket.onMessage.bind(socket)
        socket.onMessage = callback => register(event => {
          if (recoveryFault && recoveryFault.blocked) { ++recoveryFault.dropped; return }
          callback(event)
        })
        return socket
      }, randomSource: async size => Uint8Array.from(crypto.randomBytes(size)), moduleOptions: {
        noInitialRun: true, wasmBinary: require('../../NetGatewayTest/NetGatewayTest/read_wasm').readWasm(modulePath)
      }
    })
    const accountRuntime = await loadAccountForTest(runtime)
    const clientOptions = { onDiagnostic: (event, data) => { if (event === 'IDENTITY_RECHECK' && data.code) reporter.event(event + ' code=' + data.code) }, runtime, accountRuntime, product: 100, clock: () => performance.now(), fileSystem: createFileSystem(),
      fileRoot: path.join(output, 'media'), transport: {
      protocol: 3, address: '127.0.0.1', port: Number(gatewayReady[1]), platform: 3,
      deviceId: Uint8Array.from(crypto.randomBytes(16)), createSocket: () => {
        const socket = new TcpSocketHost()
        if (noDelay) {
          const connect = socket.connect
          socket.connect = function(options) { connect.call(this, options); this.socket.setNoDelay(true) }
        }
        return socket
      }, clock: () => performance.now()
    } }
    recoveryFault = recovery ? require('../lib/gatewayRecovery').configure(clientOptions) : null
    client = new CookGatewayClient(clientOptions)
    assert.equal(client.snapshot().userCategory, 'invalid')
    const login = 'v3_' + crypto.randomBytes(8).toString('hex')
    const password = crypto.randomBytes(18).toString('hex')
    // Wait by an explicitly idempotent read, never retry registration or replay accepted business.
    await until(async () => {
      if (cook.spawnError || cook.exitCode != null) throw new Error('Cook v3 exited before readiness')
      try { await client.ensureConnected(); return true } catch (error) {
        client.forget()
        if (error.detail !== undefined) error.message += ' detail=' + error.detail
        if (runtime.lastBindingError) error.message += ' host=' + runtime.lastBindingError.message
        throw error
      }
    }, 'Cook v3 endpoint', 30000)
    await until(async () => {
      try { await client.accountRequest(A.ACCOUNT_QUERY_CHANNELS, new Uint8Array(0), 3000); return true }
      catch (error) { if (error.status === 1) return false; throw error }
    }, 'Cook internal Account TLS query without replaying registration', 30000)
    const registered = await client.signIn(login, password, 'V3 Local', true)
    assert.equal(registered.account.userCategory, 'normal')
    assert.equal(registered.account.vipLevel, 0)
    assert.ok(registered.account.userId)
    const id = registered.account.userId
    report.cases.push({ name: 'illegal -> authoritative registered ordinary VIP0', pass: true })
    const recipes = await client.request({ url: '/api/recipes', data: { scope: 'catalog' } })
    assert.equal(recipes.statusCode, 200)
    assert.equal(recipes.data.ok, true)
    report.cases.push({ name: 'authenticated existing Cook recipe API over endpoint TLS', pass: true })
    const signedIn = await client.signIn(login, password, '', false)
    assert.equal(signedIn.account.userId, id)
    assert.equal(signedIn.account.userCategory, 'normal')
    assert.equal(signedIn.account.vipLevel, 0)
    report.cases.push({ name: 'new TLS generation password login retains UID and VIP0', pass: true })
    if (!threading) await require('../../CookServerTest/CookServerTest/gateway_business_test').run(client,
      () => new CookGatewayClient(Object.assign({}, clientOptions, { transport: Object.assign({}, clientOptions.transport,
        { deviceId: Uint8Array.from(crypto.randomBytes(16)) }) })), reporter)
    if (recovery) await require('../lib/gatewayRecovery').run(client, recoveryFault, reporter)
    if (threading) {
      await require('../../CookServerTest/CookServerTest/gateway_threading_test').run(client,
        () => new CookGatewayClient(Object.assign({}, clientOptions, { transport: Object.assign({}, clientOptions.transport,
          { deviceId: Uint8Array.from(crypto.randomBytes(16)) }) })), reporter, environment, cook, threadingControl)
      fs.writeFileSync(path.join(output, 'account.stop'), '')
      await environment.completed(account, 30000)
      fs.writeFileSync(path.join(output, 'gateway.stop'), '')
      await environment.completed(gateway, 30000)
      report.pass = true
      reporter.save()
      console.log('CookServer finite CTask concurrency cases 89-93: PASS')
      return
    }
    if (httpVideo) await require('../lib/gatewayHttpVideo').checkGatewayHttpVideo(client, report)
    if (performanceReview) {
      assert.ok(httpVideo, 'Performance review requires the actual HTTP media process')
      await require('../../CookServerTest/CookServerTest/gateway_performance_test').run(client, reporter)
    }
    const channels = await client.accountChannels()
    assert.equal(channels.math, true)
    assert.equal(typeof channels.sms, 'boolean')
    const beforeReset = client.snapshot().sessionMarker
    await assert.rejects(client.resetPassword(password))
    assert.ok(beforeReset)
    assert.equal(client.snapshot().sessionMarker, beforeReset)
    report.cases.push({ name: 'Account channel settings use the packaged SDK; unverified password reset leaves the current session intact', pass: true })
    const currentSession = client.snapshot().sessionMarker
    await assert.rejects(client.request({ url: '/api/videos/segment?videoId=cook_000001&startSeconds=0&durationSeconds=3',
      fileInfo: true, onPending: pending => pending.cancel() }))
    assert.equal(client.snapshot().connected, true, 'Cancelling a pending media preflight must not revoke the current online identity')
    assert.equal(client.snapshot().sessionMarker, currentSession)
    assert.equal((await client.request({ url: '/api/recipes', data: { scope: 'catalog' } })).data.ok, true)
    report.cases.push({ name: 'cancel accepted media preflight without clearing the authoritative current session', pass: true })
    client.disconnect()
    assert.equal(client.snapshot().userCategory, 'invalid')
    assert.equal(client.hasIdentity, true, 'Warm disconnect retains only the credential for an online recheck')
    const resumed = await client.request({ url: '/api/auth/session' })
    assert.equal(resumed.statusCode, 200)
    assert.equal(resumed.data.account.userId, id)
    assert.equal(client.snapshot().userCategory, 'normal')
    assert.equal(client.snapshot().vipLevel, 0)
    report.cases.push({ name: 'warm foreground restoration uses fresh TLS and actual Account verification before online identity', pass: true })
    if (voice) await require('../lib/gatewayVoice').gatewayVoice(client, reporter)
    if (reliability) {
      await require('../../CookServerTest/CookServerTest/gateway_reliability_test').run(client, reporter)
      await require('../../CookServerTest/CookServerTest/gateway_video_failure_test').run(client, reporter, environment)
    }
    if (media) {
      const timing = require('../lib/gatewayFileTiming').observe(client)
      const downloadBegan = performance.now()
      const segment = await client.files.download({ url: 'cook://gateway/api/videos/segment?videoId=cook_000001&startSeconds=0&durationSeconds=3', timeout: 30000 })
      const nextSegment = await client.files.download({ url: 'cook://gateway/api/videos/segment?videoId=cook_000001&startSeconds=3&durationSeconds=5', timeout: 30000 })
      const poster = await client.files.download({ url: 'cook://gateway/api/videos/poster?videoId=cook_000001', timeout: 30000 })
      assert.ok(fs.statSync(segment.filePath).size > 1024)
      assert.ok(fs.statSync(poster.filePath).size > 1024)
      assert.equal(fs.readFileSync(segment.filePath).subarray(4, 8).toString('ascii'), 'ftyp')
      assert.equal(fs.readFileSync(nextSegment.filePath).subarray(4, 8).toString('ascii'), 'ftyp')
      const actualStart = Object.keys(nextSegment.header).find(name => name.toLowerCase() === 'x-video-segment-start-ms')
      const totalDuration = Object.keys(nextSegment.header).find(name => name.toLowerCase() === 'x-video-duration-ms')
      assert.equal(Number(nextSegment.header[actualStart]), 3000, 'Next local MP4 retains the same-request presentation start')
      assert.ok(Number(nextSegment.header[totalDuration]) > 8000, 'Media timing headers survive the Cook envelope')
      assert.equal(fs.readFileSync(poster.filePath).subarray(0, 2).toString('hex'), 'ffd8')
      report.cases.push({ name: 'actual MP4 segment and JPEG poster through endpoint file authorization and Wasm file flow', pass: true,
        segmentBytes: fs.statSync(segment.filePath).size, nextFiveSecondsBytes: fs.statSync(nextSegment.filePath).size,
        posterBytes: fs.statSync(poster.filePath).size,
        milliseconds: performance.now() - downloadBegan })
      timing.save(path.join(output, 'file-timing.json'))
    }
    if (failover) {
      secondaryCook = environment.spawn('cook-v3-secondary', environment.serverExecutablePath, ['--gateway', '--protocol=3',
        '--gateway-pid=' + accountGateway.pid, '--product=100', '--stop-file=' + path.join(output, 'cook-secondary.stop'), '--run-for-ms=180000'])
      await ready(secondaryCook, 'cook-v3-secondary', /COOK_GATEWAY_READY endpoint=/)
      readinessClient = new CookGatewayClient(Object.assign({}, clientOptions, { transport: Object.assign({}, clientOptions.transport,
        { port: accountPort, deviceId: Uint8Array.from(crypto.randomBytes(16)) }) }))
      await until(async () => {
        try { await readinessClient.accountRequest(A.ACCOUNT_QUERY_CHANNELS, new Uint8Array(0), 3000); return true }
        catch (error) { if (error.status === 1) return false; throw error }
      }, 'secondary actual Cook internal Account dependency ready', 15000)
      readinessClient.dispose()
      readinessClient = null
      await until(() => client.network.nodes.some(point => point.port === accountPort), 'production Wasm discovers backup gateway', 10000)
      const controller = client.network
      const oldGeneration = controller.generation
      let observedInvalid = false
      const unsubscribe = client.subscribe(state => { if (state.userCategory === 'invalid') observedInvalid = true })
      gateway.kill() // Owned entry fault. Do not call signIn/ensureConnected or rebuild the primary client.
      await until(() => gateway.exitCode != null || gateway.signalCode != null, 'owned primary gateway terminated', 10000)
      await until(() => client.network === controller && controller.ready && controller.generation > oldGeneration &&
        client.snapshot().userCategory === 'normal' && client.snapshot().userId === id, 'automatic new TLS and authoritative Account refresh', 20000)
      unsubscribe()
      assert.ok(observedInvalid, 'Disconnected client retained an online identity')
      assert.equal(client.snapshot().vipLevel, 0)
      const recoveredRecipes = await client.request({ url: '/api/recipes', data: { scope: 'catalog' } })
      assert.equal(recoveredRecipes.data.ok, true)
      if (media) {
        const restoredPoster = await client.files.download({ url: 'cook://gateway/api/videos/poster?videoId=cook_000001', timeout: 30000 })
        assert.equal(fs.readFileSync(restoredPoster.filePath).subarray(0, 2).toString('hex'), 'ffd8')
      }
      report.cases.push({ name: 'actual entry loss: illegal while offline, same controller automatically restores TLS and authoritative VIP0, new Cook instance serves recipes/files', pass: true })
    }
    if (vip) {
      await require('../../CookServerTest/CookServerTest/gateway_account_test').run(client, reporter, environment, login, password)
      await client.signIn(login, password, '', false)
    }
    replacement = new CookGatewayClient(Object.assign({}, clientOptions, { transport: Object.assign({}, clientOptions.transport,
      { deviceId: Uint8Array.from(crypto.randomBytes(16)) }) }))
    assert.equal(replacement.snapshot().userCategory, 'invalid')
    const newPhone = await replacement.signIn(login, password, '', false)
    assert.equal(newPhone.account.userId, id)
    assert.equal(newPhone.account.vipLevel, 0)
    await until(() => client.snapshot().userCategory === 'invalid', 'old phone invalidated by authoritative replacement event', 10000)
    const newRecipes = await replacement.request({ url: '/api/recipes', data: { scope: 'catalog' } })
    assert.equal(newRecipes.data.ok, true)
    report.cases.push({ name: 'new phone replaces old session; authoritative event reaches old client and new phone remains usable', pass: true })
    replacement.dispose()
    replacement = null
    client.dispose()
    client = null
    if (wechat) {
      await require('../lib/gatewayV3Gui').gatewayV3Gui(config, environment, reporter,
        Number(gatewayReady[1]), login, password, id, video, voice, vip)
    }
    if (failover) {
      // The old process intentionally waits to re-register with its local gateway; stop it through its owned control file.
      fs.writeFileSync(path.join(output, 'cook.stop'), '')
      await environment.completed(cook, 30000)
      fs.writeFileSync(path.join(output, 'cook-secondary.stop'), '')
      await environment.completed(secondaryCook, 30000)
    } else {
      fs.writeFileSync(path.join(output, 'cook.stop'), '')
      await environment.completed(cook, 30000)
    }
    if (reliability) {
      for (const name of [path.parse(environment.serverExecutablePath).name, path.parse(environment.serverExecutablePath).name.replace('CookServer', 'CookHttpServer')]) {
        const archive = path.join(output, name + '_log')
        assert.ok(fs.existsSync(archive), name + ' log archive missing')
        const sessions = fs.readdirSync(archive)
        assert.ok(sessions.some(session => fs.readdirSync(path.join(archive, session)).some(file => file.endsWith('.log'))), name + ' archive has no log')
        assert.ok(!fs.readdirSync(output).some(file => file.startsWith(name + '_') && file.endsWith('.0.log')), name + ' active entity log was not archived')
      }
      report.cases.push({ name: '957 normal CookServer and owned HTTP shutdown archive actual log files', pass: true })
    }
    fs.writeFileSync(path.join(output, 'account.stop'), '')
    await environment.completed(account, 30000)
    fs.writeFileSync(path.join(output, 'gateway.stop'), '')
    if (splitNode) {
      fs.writeFileSync(path.join(output, 'account-gateway.stop'), '')
      await environment.completed(accountGateway, 30000)
    }
    if (!failover) await environment.completed(gateway, 30000)
    if (httpVideo) {
      const orphanCheck = environment.spawn('cook-owned-http-exit', environment.serverExecutablePath,
        ['--http-only', '--run-for-ms=60000'])
      const owned = await ready(orphanCheck, 'cook-owned-http-exit', /COOK_VIDEO_HTTP_READY port=(\d+) pid=(\d+)/)
      const childName = require('node:child_process').execFileSync('powershell.exe', ['-NoProfile', '-NonInteractive',
        '-Command', '(Get-Process -Id ' + Number(owned[2]) + ' -ErrorAction Stop).ProcessName'],
      { timeout: 5000, windowsHide: true, encoding: 'utf8' }).trim()
      assert.equal(childName, path.parse(environment.serverExecutablePath).name.replace('CookServer', 'CookHttpServer'), 'Media must run in its independently linked image')
      report.cases.push({ name: 'CookServer starts the separately named matching-version CookHttpServer process',
        pass: true, childImage: childName })
      orphanCheck.kill() // Only this test's parent, to exercise Job kill-on-close.
      await until(() => orphanCheck.exitCode != null || orphanCheck.signalCode != null, 'owned parent terminated', 5000)
      await until(() => {
        try { process.kill(Number(owned[2]), 0); return false }
        catch (error) { if (error.code === 'ESRCH') return true; throw error }
      }, 'video HTTP child also exited after parent was killed', 5000)
      report.cases.push({ name: 'abnormal CookServer termination also terminates owned HTTP child', pass: true })
    }
    report.pass = true
    report.internalAccountOnSeparateAuthenticatedNode = splitNode
    reporter.save()
    console.log('CookWx + actual CookServer + actual AccountServer + opaque gateway v3: PASS')
  } catch (error) {
    report.pass = false
    report.error = error.stack || String(error)
    reporter.save()
    throw error
  } finally {
    if (replacement) replacement.dispose()
    if (readinessClient) readinessClient.dispose()
    if (client) client.dispose()
    await environment.stop()
    reporter.save()
  }
}

main().catch(error => { console.error(error.stack || String(error)); process.exitCode = 1 })
