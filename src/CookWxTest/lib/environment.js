const fs = require('node:fs')
const path = require('node:path')
const net = require('node:net')
const { spawn, execFile } = require('node:child_process')
const execFileAsync = require('node:util').promisify(execFile)
const { until } = require('./wait')
const { TestHttpClient } = require('./http')
const { hashFile } = require('./report')
const { instrumentWxml } = require('./selectors')

async function portFree(port) {
  await new Promise((resolve, reject) => {
    const probe = net.createServer()
    probe.once('error', () => reject(new Error(`测试端口 ${port} 已占用，拒绝连接或停止已有实例`)))
    probe.listen(port, '127.0.0.1', () => probe.close(resolve))
  })
}

async function portReady(port) {
  return new Promise(resolve => {
    const socket = net.connect({ host: '127.0.0.1', port })
    const finish = ready => { socket.destroy(); resolve(ready) }
    socket.once('connect', () => finish(true))
    socket.once('error', () => finish(false))
    socket.setTimeout(500, () => finish(false))
  })
}

function copyDirectory(source, target) {
  if (fs.existsSync(target) && fs.lstatSync(target).isSymbolicLink()) throw new Error(`拒绝写入链接 ${target}`)
  fs.mkdirSync(target, { recursive: true })
  for (const entry of fs.readdirSync(source, { withFileTypes: true })) {
    if (entry.isSymbolicLink()) throw new Error(`拒绝复制链接 ${entry.name}`)
    const from = path.join(source, entry.name)
    const to = path.join(target, entry.name)
    if (fs.existsSync(to) && fs.lstatSync(to).isSymbolicLink()) throw new Error(`拒绝覆盖链接 ${to}`)
    if (entry.isDirectory()) copyDirectory(from, to)
    else fs.copyFileSync(from, to)
  }
}

class TestEnvironment {
  constructor(config, reporter, signal) {
    this.config = config
    this.reporter = reporter
    this.signal = signal
    this.root = path.join(config.tempRoot, reporter.runId)
    this.projectPath = config.uniqueProject ? path.join(this.root, 'project') : path.join(config.tempRoot, 'project')
    this.serverPath = path.join(this.root, 'server')
    this.resourcePath = path.join(this.root, 'CookServerRes')
    this.serverExecutablePath = path.join(this.serverPath, 'CookServer1.1.exe')
    this.children = []
    this.stopped = false
    this.lockPath = path.join(config.tempRoot, 'runner.lock')
  }

  prepare({ client = true } = {}) {
    if (fs.existsSync(this.root)) throw new Error('测试批次目录已存在')
    fs.mkdirSync(this.root, { recursive: true })
    this.lockHandle = fs.openSync(this.lockPath, 'wx')
    fs.writeFileSync(this.lockHandle, JSON.stringify({ runId: this.reporter.runId, pid: process.pid }))
    if (client) this.prepareClient()
    this.prepareServer()
  }

  prepareClient() {
    const { config } = this
    const ownershipFile = config.uniqueProject ? path.join(this.root, 'project.owner.json') : path.join(config.tempRoot, 'project.owner.json')
    if (fs.existsSync(this.projectPath)) {
      if (!fs.existsSync(ownershipFile)) throw new Error('固定测试副本目录已存在但无归属标记，拒绝覆盖')
      const ownership = JSON.parse(fs.readFileSync(ownershipFile, 'utf8'))
      if (ownership.owner !== 'CookWxTest' || ownership.path !== this.projectPath) throw new Error('测试副本归属不匹配')
    }
    fs.writeFileSync(ownershipFile, JSON.stringify({ owner: 'CookWxTest', path: this.projectPath }))
    // Use the exact public-SDK assembly path exercised by release and preview.
    const { execFileSync } = require('node:child_process')
    const sdkRoot = process.env.COOK_WASM_SDK_ROOT || config.repositoryRoot
    const sdk = require(path.join(sdkRoot, 'include/NetPeer/NetPeerAPI.js')).sdk
    execFileSync(process.env.CLOUD_REBUILD_PYTHON || 'python', [path.join(config.projectRoot, 'scripts/assemble_project.py'),
      '--output', this.projectPath, '--configuration', sdk.configuration, '--bits', String(sdk.bits),
      '--sdk-root', sdkRoot], { windowsHide: true, stdio: 'pipe' })
    const markWxml = directory => {
      for (const entry of fs.readdirSync(directory, { withFileTypes: true })) {
        const file = path.join(directory, entry.name)
        if (entry.isDirectory()) markWxml(file)
        else if (entry.name.endsWith('.wxml')) fs.writeFileSync(file, instrumentWxml(fs.readFileSync(file, 'utf8')))
      }
    }
    markWxml(this.projectPath)
    const configFile = path.join(this.projectPath, 'utils/config.js')
    let source = fs.readFileSync(configFile, 'utf8')
    if (!/const USE_LOCAL_SERVER = (?:false|true)/.test(source) || !/const LOCAL_API_PORT = \d+/.test(source)) throw new Error('CookWx 配置结构改变，拒绝自动替换')
    source = source.replace(/const USE_LOCAL_SERVER = (?:false|true)/, 'const USE_LOCAL_SERVER = true').replace(/const LOCAL_API_PORT = \d+/, `const LOCAL_API_PORT = ${config.serverPort}`)
    const transport = config.networkTransport || 'http'
    if (!['http', 'gateway'].includes(transport) || !/const NETWORK_TRANSPORT = '[a-z]+'/.test(source)) throw new Error('无效测试网络模式')
    // 历史HTTP回归仍明确使用隔离HTTP实例；新入口显式选择网关，不受正式配置影响。
    source = source.replace(/const NETWORK_TRANSPORT = '[a-z]+'/, `const NETWORK_TRANSPORT = '${transport}'`)
    fs.writeFileSync(configFile, source)
    const projectFile = path.join(this.projectPath, 'project.config.json')
    const project = JSON.parse(fs.readFileSync(projectFile, 'utf8'))
    project.projectname = 'CookWxTest'
    project.setting = { ...project.setting, urlCheck: false }
    fs.writeFileSync(projectFile, JSON.stringify(project, null, 2))
    if (config.videoProbeOnly) {
      copyDirectory(path.join(config.projectRoot, 'fixtures/nativeVideo'), path.join(this.projectPath, 'pages/nativeProbe'))
      const appConfigPath = path.join(this.projectPath, 'app.json')
      const appConfig = JSON.parse(fs.readFileSync(appConfigPath, 'utf8'))
      appConfig.pages.push('pages/nativeProbe/native')
      fs.writeFileSync(appConfigPath, JSON.stringify(appConfig, null, 2))
    }
    const privateFile = path.join(this.projectPath, 'project.private.config.json')
    fs.writeFileSync(privateFile, JSON.stringify({ projectname: project.projectname, setting: { urlCheck: false }, libVersion: project.libVersion }, null, 2))
    // 只在本批副本加入观察桥；真实 wx API 照常执行，成功状态不由测试赋值。
    const appFile = path.join(this.projectPath, 'app.js')
    const localPlayer = /const VIDEO_PLAYER_BACKEND = 'local-segments'/.test(source)
    const mediaBase = 'http://127.0.0.1:' + (config.videoHttpPort || config.serverPort + 1)
    // Archived playback cases run only inside this instrumented project.
    for (const file of ['videoCacheFiles', 'videoDownloadQueue', 'videoSegmentCache', 'videoSegmentDownload', 'videoLocalPreview']) {
      fs.copyFileSync(path.join(config.projectRoot, 'fixtures/legacy-video', file + '.js'), path.join(this.projectPath, 'utils', file + '.js'))
    }
    const observation = `const __cookTestConfig = require('./utils/config')\nconst __cookTestCache = require('./utils/videoSegmentCache')\nwx.__cookTestNetwork = []\n;['request', 'downloadFile'].forEach(function(method) {\n  const original = wx[method]\n  wx[method] = function(options) {\n    const url = String(options.url || '')\n    if (url.indexOf(__cookTestConfig.BASE_URL + '/') !== 0 && url.indexOf(${JSON.stringify(mediaBase + '/')}) !== 0) throw new Error('测试副本拒绝非隔离服务器请求：' + url.split('?')[0])\n    const record = { method: method, url: url, startedAt: Date.now(), status: 0 }\n    wx.__cookTestNetwork.push(record)\n    if (wx.__cookTestNetwork.length > 2000) wx.__cookTestNetwork.shift()\n    const success = options.success\n    const fail = options.fail\n    return original.call(wx, Object.assign({}, options, { success: function(result) { record.status = result.statusCode; record.finishedAt = Date.now(); if (success) success(result) }, fail: function(error) { record.error = error.errMsg || 'request failed'; record.finishedAt = Date.now(); if (fail) fail(error) } }))\n  }\n})\n`
    let app = fs.readFileSync(appFile, 'utf8')
    app = app.replace('  globalData: {', `  __cookTest: { runId: ${JSON.stringify(this.reporter.runId)}, config: __cookTestConfig, cache: __cookTestCache, gateway: require('./utils/cookGateway'), fileIo: require('./utils/cookGatewayFileIo').CookGatewayFileIo },\n  globalData: {`)
    const runtimeErrors = `wx.__cookAppErrors = []\nconst __recordCookError = function(kind, message) {\n  wx.__cookAppErrors.push({ kind: kind, message: String(message || 'unknown error').slice(0, 400) })\n  if (wx.__cookAppErrors.length > 100) wx.__cookAppErrors.shift()\n}\nwx.onError(function(message) { __recordCookError('error', message) })\nwx.onUnhandledRejection(function(event) { __recordCookError('unhandledRejection', event.reason && event.reason.message) })\n`
    fs.writeFileSync(appFile, observation + runtimeErrors + app)
    if (config.videoMetrics && !localPlayer) fs.appendFileSync(appFile, '\n' + fs.readFileSync(path.join(config.projectRoot, 'fixtures/wasm-metrics.js'), 'utf8'))
    fs.appendFileSync(appFile, "\ngetApp().__cookTest.api = require('./utils/api')\ngetApp().__cookTest.voice = require('./utils/voice')\n")
    if (config.videoMetrics) {
      const playerFile = path.join(this.projectPath, 'components/cachedVideoPlayer/cachedVideoPlayer.js')
      const playerSource = fs.readFileSync(playerFile, 'utf8')
      const player = require('./mediaObservation').instrumentPlayer(playerSource)
      fs.writeFileSync(playerFile, player)
    }
    const clientPath = path.join(this.projectPath, 'utils/cookGatewayClient.js')
    fs.appendFileSync(clientPath, `\n;['request', 'accountRequest'].forEach(name => {\n  const original = CookGatewayClient.prototype[name]\n  CookGatewayClient.prototype[name] = function(...args) {\n    const began = Date.now()\n    return original.apply(this, args).finally(() => {\n      const samples = wx.__cookRpcStages = wx.__cookRpcStages || []\n      samples.push({ name, operation: name === 'request' ? args[0].url : args[0], at: began, milliseconds: Date.now() - began })\n      if (samples.length > 300) samples.shift()\n    })\n  }\n})\n`)
    const previewPath = path.join(this.projectPath, 'utils/videoLocalPreview.js')
    if (!localPlayer) fs.appendFileSync(previewPath, `\nconst __previewHandle = LocalVideoPreview.prototype.handle\nLocalVideoPreview.prototype.handle = function(event) {\n  const samples = wx.__cookNativeEvents = wx.__cookNativeEvents || []\n  samples.push({ name: event.type, generation: this.generation, detail: event.detail, target: this.startSeconds, at: Date.now() })\n  if (samples.length > 300) samples.shift()\n  return __previewHandle.call(this, event)\n}\n`)
    fs.appendFileSync(appFile, '\nwx.__cookNetworkImplementation = ' + JSON.stringify({
      client: hashFile(path.join(this.projectPath, 'network/NetWxClient.js')),
      socket: hashFile(path.join(this.projectPath, 'cache/NetPeerAPI.js')),
      sender: hashFile(path.join(this.projectPath, 'cache/NetPeerAPI.js')),
      wasm: sdk.wasmSha256,
      wasmBr: hashFile(path.join(this.projectPath, 'cache/' + sdk.wasm + '.br'))
    }) + '\n')
    // Observe only the owned copy. The production file protocol and callbacks
    // are unchanged; no timing data is injected into the business response.
    const fileIoPath = path.join(this.projectPath, 'utils/cookGatewayFileIo.js')
    fs.appendFileSync(fileIoPath, `\nconst __originalIoCall = CookGatewayFileIo.prototype.call\nCookGatewayFileIo.prototype.call = function(name, options) {\n  const began = Date.now()\n  return __originalIoCall.call(this, name, options).finally(() => {\n    const samples = wx.__cookFileIoSamples = wx.__cookFileIoSamples || []\n    samples.push({ name, at: began, milliseconds: Date.now() - began })\n    if (samples.length > 5000) samples.shift()\n  })\n}\n`)
    const filesPath = path.join(this.projectPath, 'utils/cookGatewayFiles.js')
    const flowPath = path.join(this.projectPath, 'network/NetWxFileFlow.js')
    fs.appendFileSync(flowPath, `
const __OriginalFileFlow = module.exports.NetWxFileFlow
module.exports.NetWxFileFlow = class extends __OriginalFileFlow {
  constructor(...args) {
    super(...args)
    const originalJob = this.job
    this.job = function(work, completed) {
      const observe = fn => (...values) => {
        const failed = error => { const errors = wx.__cookFileErrors = wx.__cookFileErrors || []; errors.push({ at: Date.now(), message: String(error.message || error.errMsg || error).slice(0, 300) }); if (errors.length > 100) errors.shift(); throw error }
        try { const result = fn(...values); return result && typeof result.catch === 'function' ? result.catch(failed) : result } catch (error) { return failed(error) }
      }
      return originalJob.call(this, observe(work), observe(completed))
    }
  }
}
`)
    fs.appendFileSync(filesPath, `\n;['open', 'flow'].forEach(name => {\n  const original = CookGatewayFiles.prototype[name]\n  CookGatewayFiles.prototype[name] = function() {\n    const began = Date.now()\n    const bytes = name === 'flow' && arguments[1] ? arguments[1].info.total : 0\n    return original.apply(this, arguments).finally(() => {\n      const samples = wx.__cookFileStages = wx.__cookFileStages || []\n      samples.push({ name, bytes, at: began, milliseconds: Date.now() - began })\n      if (samples.length > 500) samples.shift()\n    })\n  }\n})\n`)
  }

  prepareServer() {
    const { config } = this
    fs.mkdirSync(this.serverPath)
    for (const entry of fs.readdirSync(config.serverRoot, { withFileTypes: true })) {
      if (entry.isFile() && /\.(exe|dll)$/i.test(entry.name)) fs.copyFileSync(path.join(config.serverRoot, entry.name), path.join(this.serverPath, entry.name))
    }
    if (config.serverExecutable) fs.copyFileSync(config.serverExecutable, this.serverExecutablePath)
    const mediaExecutablePath = path.join(this.serverPath, path.basename(this.serverExecutablePath).replace(/^CookServer/, 'CookHttpServer'))
    if (!fs.existsSync(mediaExecutablePath)) throw new Error('测试包缺少同版本独立媒体程序：' + path.basename(mediaExecutablePath))
    copyDirectory(path.join(config.serverResourceRoot || config.serverRoot, config.serverRecipesDirectory || 'res/recipes'), path.join(this.serverPath, 'res/recipes'))
    fs.mkdirSync(path.join(this.serverPath, 'res/video'), { recursive: true })
    // 真实素材只读；只复制一条，减少初始化耗时、流量与磁盘使用。
    this.fixture = path.join(config.serverResourceRoot || config.serverRoot, config.serverVideoDirectory || 'res/video', 'cook_000001.mp4')
    fs.copyFileSync(this.fixture, path.join(this.serverPath, 'res/video/cook_000001.mp4'))
    this.fixtureLastWriteTime = fs.statSync(path.join(this.serverPath, 'res/video/cook_000001.mp4')).mtimeMs
    fs.mkdirSync(path.join(this.root, 'mysql/data'), { recursive: true })
    fs.mkdirSync(path.join(this.root, 'mysql/tmp'), { recursive: true })
    fs.mkdirSync(path.join(this.root, 'redis'), { recursive: true })
    const ini = `[Server]\r\nPublicIp=127.0.0.1\r\nListenHost=127.0.0.1\r\nPort=${config.serverPort}\r\nWorkerThreads=8\r\nMaxRequestBytes=1048576\r\n[Storage]\r\nBackend=redis_mysql\r\nRecipeResourceDirectoryName=res/recipes\r\nVideoStorageDirectoryName=data/videos/files\r\n[Dependencies]\r\nAutoStart=false\r\n[MySQL]\r\nHost=127.0.0.1\r\nPort=${config.mysqlPort}\r\nUser=root\r\nPassword=\r\nDatabase=cook_wx_test\r\nAutoStart=false\r\n[Redis]\r\nHost=127.0.0.1\r\nPort=${config.redisPort}\r\nDbIndex=0\r\nKeyPrefix=cook_wx_test\r\nAutoStart=false\r\n[Account]\r\nDefaultCoins=100\r\nDefaultYuanbao=100\r\nAdRequiredSeconds=3\r\nCheckinRewardCoins=5\r\nAdRewardCoins=30\r\n[Voice]\r\nTtsProvider=${config.voiceProvider}\r\n[Log]\r\nPath=${this.reporter.directory.replace(/\\/g, '/')}\r\nOutputConsole=false\r\nArchiveOldLog=false\r\n`
    const videoIni = '\r\n[VideoHttp]\r\nListenHost=127.0.0.1\r\nPort=' + (config.videoHttpPort || config.serverPort + 1) + '\r\n'
    fs.writeFileSync(path.join(this.serverPath, 'CookServer.ini'), ini.replace('[Storage]\r\n', '[Storage]\r\nResourceRoot=' + this.resourcePath.replace(/\\/g, '/') + '\r\n') + videoIni)
    this.reporter.report.environment = {
      ...this.reporter.report.environment, projectPath: fs.existsSync(this.projectPath) ? this.projectPath : undefined, sourcePath: config.sourceRoot,
      serverPath: this.serverExecutablePath, serverSha256: hashFile(this.serverExecutablePath),
      mediaServerPath: mediaExecutablePath, mediaServerSha256: hashFile(mediaExecutablePath),
      voiceEngine: "system-sapi",
      configSha256: hashFile(path.join(this.serverPath, 'CookServer.ini')), sourceConfigSha256: hashFile(path.join(config.sourceRoot, 'utils/config.js')),
      cliPath: config.cliPath, isolation: { host: '127.0.0.1', serverPort: config.serverPort, mysqlPort: config.mysqlPort, redisPort: config.redisPort },
      overrides: { voiceProvider: config.voiceProvider, adRequiredSeconds: 3, defaultCoins: 100 },
      fixture: { path: this.fixture, sha256: hashFile(this.fixture), bytes: fs.statSync(this.fixture).size }
    }
    this.reporter.save()
    this.reporter.event(`已创建隔离服务端 ${this.serverPath}`)
  }

  spawn(name, executable, args, input) {
    if (!fs.existsSync(executable)) throw new Error(`缺少 ${name}：${executable}`)
    const log = fs.openSync(path.join(this.reporter.directory, name + '.log'), 'a')
    const child = spawn(executable, args, { cwd: this.root, windowsHide: true, stdio: ['pipe', log, log] })
    fs.closeSync(log)
    child.spawnError = null
    child.on('error', error => { child.spawnError = error })
    if (input != null) child.stdin.end(input)
    else child.stdin.end()
    this.children.push({ name, child })
    this.reporter.event(`启动 ${name} pid=${child.pid}`)
    return child
  }

  async completed(child, timeoutMs) {
    await until(() => child.spawnError || child.exitCode != null || child.signalCode != null, '子进程实际退出', timeoutMs, this.signal)
    if (child.spawnError) throw child.spawnError
    if (child.exitCode !== 0) throw new Error(`子进程退出 ${child.exitCode}，查看本批日志`)
  }

  async startBackend() {
    const { config } = this
    for (const port of [config.serverPort, config.mysqlPort, config.redisPort]) await portFree(port)
    const mysqld = path.join(config.mysqlHome, 'bin/mysqld.exe')
    const dataPath = path.join(this.root, 'mysql/data')
    const mysqlArgs = ['--no-defaults', `--basedir=${config.mysqlHome}`, `--datadir=${dataPath}`, '--innodb-buffer-pool-size=32M', `--tmpdir=${path.join(this.root, 'mysql/tmp')}`, '--console']
    // Initialize only the data directory owned by this test run.
    const legacy = fs.existsSync(path.join(config.mysqlHome, 'share/mysql_system_tables.sql'))
    if (legacy) {
      const tables = fs.readFileSync(path.join(config.mysqlHome, 'share/mysql_system_tables.sql'), 'utf8')
      const users = fs.readFileSync(path.join(config.mysqlHome, 'share/mysql_system_tables_data.sql'), 'utf8')
      const bootstrap = 'CREATE DATABASE mysql;\nUSE mysql;\n' + tables + '\n' + users + '\n'
      await this.completed(this.spawn('mysql-bootstrap', mysqld, [...mysqlArgs, '--bootstrap'], bootstrap), config.startupTimeoutMs)
    } else {
      // Windows MySQL 8 otherwise spawns the database as a child of a monitor.
      if (process.platform === 'win32') mysqlArgs.push('--no-monitor')
      await this.completed(this.spawn('mysql-bootstrap', mysqld, [...mysqlArgs, '--initialize-insecure']), config.startupTimeoutMs)
      mysqlArgs.push('--mysqlx=OFF')
    }
    this.mysqlPidFile = path.join(this.root, 'mysql/mysql.pid')
    const mysql = this.spawn('mysql', mysqld, [...mysqlArgs, '--bind-address=127.0.0.1', `--port=${config.mysqlPort}`, `--pid-file=${this.mysqlPidFile}`])
    await until(async () => {
      if (mysql.spawnError || mysql.exitCode != null) throw new Error('MySQL 启动退出')
      return this.mysqlOwnsPid(mysql) && portReady(config.mysqlPort)
    }, '隔离 MySQL 的 PID 与端口', config.startupTimeoutMs, this.signal)
    const redis = this.spawn('redis', path.join(config.redisHome, 'redis-server.exe'), ['--bind', '127.0.0.1', '--port', String(config.redisPort), '--dir', path.join(this.root, 'redis'), '--save', '', '--appendonly', 'no'])
    await until(async () => { if (redis.spawnError || redis.exitCode != null) throw new Error('Redis 启动退出'); return portReady(config.redisPort) }, '隔离 Redis 端口', config.startupTimeoutMs, this.signal)
    if (config.gatewayOnly) {
      this.reporter.event('隔离 MySQL / Redis 已就绪；业务由本批网关模式进程启动')
      return
    }
    const server = this.spawn('cook-server', this.serverExecutablePath, config.serverArguments || ['--http-only'])
    const client = new TestHttpClient(config.serverPort, this.signal)
    await until(async () => {
      if (server.spawnError || server.exitCode != null) throw new Error('CookServer 启动退出')
      try { const result = await client.request('/api/health', { timeoutMs: 1000 }); return result.status === 200 && result.json && result.json.ok === true } catch (_) { return false }
    }, '隔离 CookServer 健康检查', config.startupTimeoutMs, this.signal)
    this.reporter.event('隔离 CookServer / MySQL / Redis 已就绪')
  }

  async runServerTests(stress, signal) {
    const directory = path.join(this.root, stress ? 'server-test-stress' : 'server-test-instant')
    fs.mkdirSync(directory, { recursive: true })
    const executable = path.join(directory, 'CookServerTest1.1.exe')
    fs.copyFileSync(this.config.serverTestExecutable, executable)
    // 原生Test与服务使用同一批运行库，不能依赖开发机全局DLL搜索路径。
    for (const entry of fs.readdirSync(this.serverPath, { withFileTypes: true })) {
      if (entry.isFile() && /\.dll$/i.test(entry.name)) {
        fs.copyFileSync(path.join(this.serverPath, entry.name), path.join(directory, entry.name))
      }
    }
    // C++ Test直接只读本批外部资源，不再为旧目录关系复制整份视频。
    const args = [`--host=127.0.0.1`, `--port=${this.config.serverPort}`, '--timeoutMs=15000', `--resourceRoot=${this.resourcePath}`, `--userPrefix=cw_${stress ? 's' : 'i'}_${this.reporter.runId.replace(/[^a-zA-Z0-9]/g, '').slice(-24)}`]
    if (this.config.voiceProvider === 'disabled') args.push('--allowDisabledVoice')
    if (stress) args.push(`--stressThreads=${this.config.serverStressThreads}`, `--stressLoops=${this.config.serverStressLoops}`)
    else args.push('--noStress')
    const child = this.spawn(stress ? 'server-test-stress' : 'server-test', executable, args)
    const cancel = () => child.kill()
    signal.addEventListener('abort', cancel, { once: true })
    const reportPath = path.join(directory, 'CookServerTestReport.txt')
    const target = path.join(this.reporter.directory, stress ? 'CookServerTest-stress.txt' : 'CookServerTest.txt')
    try { await this.completed(child, 1320000) } finally {
      signal.removeEventListener('abort', cancel)
      if (fs.existsSync(reportPath)) fs.copyFileSync(reportPath, target)
    }
    if (!fs.existsSync(reportPath)) throw new Error('CookServerTest 未生成报告')
    this.reporter.report.environment.serverTestSha256 = hashFile(executable)
    this.reporter.save()
    return { reportPath: target, executable, args }
  }

  mysqlOwnsPid(child) {
    try { return Number(fs.readFileSync(this.mysqlPidFile, 'utf8').trim()) === child.pid }
    catch (error) { if (error.code === 'ENOENT') return false; throw error }
  }

  async stopMysql(child) {
    const exited = () => child.exitCode != null || child.signalCode != null
    if (this.mysqlOwnsPid(child)) {
      try {
        await execFileAsync(path.join(this.config.mysqlHome, 'bin/mysqladmin.exe'),
          ['--no-defaults', '--protocol=TCP', '--host=127.0.0.1', '--port=' + this.config.mysqlPort,
            '--user=root', '--skip-password', '--connect-timeout=3', 'shutdown'], { windowsHide: true, timeout: 10000 })
        await until(exited, '本批 MySQL 正常退出', 5000)
      } catch (error) { this.reporter.event('MySQL 正常关闭未确认：' + error.message) }
    }
    if (!exited()) child.kill()
    await until(exited, '本批 mysqld 退出', 10000)
    this.reporter.event('已确认本批 mysqld 退出 pid=' + child.pid)
  }

  async stop() {
    if (this.stopped) return
    this.stopped = true
    // 只处置通过本对象 spawn 创建、仍持有句柄的子进程，不按进程名查杀。
    for (const { name, child } of [...this.children].reverse()) {
      if (child.exitCode == null && child.signalCode == null && child.pid) {
        if (name === 'mysql') {
          await this.stopMysql(child)
          continue
        }
        this.reporter.event(`停止本批 ${name} pid=${child.pid}（Windows 子进程终止，不作为优雅退出验证）`)
        child.kill()
        await until(() => child.exitCode != null || child.signalCode != null, name + ' 收尾', 10000).catch(error => this.reporter.event(error.message))
      }
    }
    if (this.lockHandle != null) {
      fs.closeSync(this.lockHandle)
      this.lockHandle = null
      const ownership = JSON.parse(fs.readFileSync(this.lockPath, 'utf8'))
      if (ownership.runId === this.reporter.runId && ownership.pid === process.pid) fs.unlinkSync(this.lockPath)
    }
  }
}

async function waitForPort(port, child, timeoutMs, signal) {
  await until(async () => {
    if (child.spawnError || child.exitCode != null) throw new Error('本批子进程启动退出')
    return portReady(port)
  }, '本批子进程端口', timeoutMs, signal)
}

module.exports = { TestEnvironment, portFree, copyDirectory, waitForPort }
