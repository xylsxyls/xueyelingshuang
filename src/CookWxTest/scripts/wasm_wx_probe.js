'use strict'
// Official WX probe of the real Cook login bootstrap. Reporting never blocks
// initialization; automation is a second way to read the same runtime result.
const fs = require('node:fs')
const path = require('node:path')
const http = require('node:http')
const net = require('node:net')
const crypto = require('node:crypto')
const assert = require('node:assert/strict')
const { spawn, execFileSync } = require('node:child_process')
const { connectBounded } = require('../lib/automationConnection')

async function main() {
  const options = {}
  for (const argument of process.argv.slice(2)) {
    const split = argument.indexOf('=')
    const key = argument.slice(0, split)
    assert.ok(split > 0 && ['--output', '--sdk-root', '--bits', '--cli', '--timeout-ms'].includes(key) &&
      !Object.hasOwn(options, key), 'Unknown/repeated probe option')
    options[key] = argument.slice(split + 1)
  }
  const root = path.resolve(__dirname, '../../..')
  const output = path.resolve(options['--output'] || '')
  assert.ok(output.startsWith(path.join(root, 'src/temp') + path.sep) && !fs.existsSync(output), 'Use a fresh owned src/temp output')
  const bits = Number(options['--bits'] || 32)
  const timeoutMs = Number(options['--timeout-ms'] || 60000)
  assert.ok([32, 64].includes(bits), 'Use bits 32 or 64')
  assert.ok(Number.isInteger(timeoutMs) && timeoutMs >= 15000 && timeoutMs <= 180000, 'Invalid probe timeout')
  const sdkRoot = path.resolve(options['--sdk-root'] || (bits === 64 ? path.join(root, 'lib/Wasm64SDK') : root))
  const identity = Object.fromEntries(['NetPeer', 'Account'].map(name =>
    [name, require(path.join(sdkRoot, 'include', name, name + 'API.js')).sdk]))
  for (const entry of Object.values(identity)) {
    assert.equal(entry.bits, bits)
    assert.equal(entry.configuration, 'release')
  }
  const cli = options['--cli'] || path.join(process.env['ProgramFiles(x86)'] || 'C:/Program Files (x86)', 'Tencent/微信web开发者工具/cli.js')
  // Official cli.js derives its installation from process.execPath.
  const cliNode = path.join(path.dirname(cli), process.platform === 'win32' ? 'node.exe' : 'node')
  assert.ok(fs.existsSync(cli) && fs.existsSync(cliNode), 'Official CLI and bundled Node are required')
  fs.mkdirSync(output, { recursive: true })
  const project = path.join(output, 'project')
  execFileSync(process.env.CLOUD_REBUILD_PYTHON || 'python', [path.join(root, 'src/CookWxTest/scripts/assemble_project.py'),
    '--output', project, '--bits', String(bits), '--sdk-root', sdkRoot,
    '--address', '127.0.0.1', '--port', '16503'], { windowsHide: true, stdio: 'pipe' })
  const nonce = crypto.randomBytes(16).toString('hex')
  let finish, mini, child, timer, complete = false, result
  const telemetry = []
  const completed = new Promise(resolve => { finish = value => { if (!complete) { complete = true; resolve(value) } } })
  const server = http.createServer((request, response) => {
    if (request.method !== 'POST' || request.url !== '/' + nonce) { response.writeHead(404); response.end(); return }
    let body = ''
    request.on('data', bytes => { body += bytes; if (body.length > 16384) request.destroy() })
    request.on('end', () => {
      try {
        const value = JSON.parse(body)
        telemetry.push(value)
        response.writeHead(200, { 'content-type': 'application/json' }); response.end('{}')
        if (value.finished) finish(value)
      } catch (_) { response.writeHead(400); response.end() }
    })
  })
  server.on('clientError', (_, socket) => socket.destroy())
  await new Promise((resolve, reject) => { server.once('error', reject); server.listen(0, '127.0.0.1', resolve) })
  const portProbe = net.createServer()
  await new Promise((resolve, reject) => { portProbe.once('error', reject); portProbe.listen(0, '127.0.0.1', resolve) })
  const automationPort = portProbe.address().port
  await new Promise(resolve => portProbe.close(resolve))
  const url = 'http://127.0.0.1:' + server.address().port + '/' + nonce
  fs.writeFileSync(path.join(project, 'project.private.config.json'), JSON.stringify({
    projectname: 'CookWxWasmProbe', setting: { urlCheck: false }
  }))
  fs.writeFileSync(path.join(project, 'app.json'), JSON.stringify({ pages: ['pages/wxBindingProbe/index'],
    window: { navigationBarTitleText: 'CookWx Wasm 验证' } }))
  fs.mkdirSync(path.join(project, 'pages/wxBindingProbe'), { recursive: true })
  fs.writeFileSync(path.join(project, 'pages/wxBindingProbe/index.js'),
    'Page({data:{stage:"等待运行"},onReady(){getApp().run()}})')
  fs.writeFileSync(path.join(project, 'pages/wxBindingProbe/index.wxml'), '<view>{{stage}}</view>')
  fs.writeFileSync(path.join(project, 'app.js'), `
const stages = []
function report(value) {
  const snapshot = Object.assign({}, value, {stages: stages.slice()})
  getApp().__cookWasmProbe = snapshot
  const page = getCurrentPages().slice(-1)[0]
  if (page) page.setData({stage: value.stage})
  try { wx.request({url:${JSON.stringify(url)},method:'POST',data:snapshot,timeout:3000,fail(){}}) } catch (_) {}
}
function stage(name, detail) { stages.push(Object.assign({stage:name},detail)); report({stage:name}) }
function check(value, message) { if (!value) throw new Error(message) }
async function run() {
  let client
  try {
    const system = wx.getSystemInfoSync()
    stage('WX_STARTED', {SDKVersion:system.SDKVersion,platform:system.platform,wasm:typeof WXWebAssembly})
    const gateway = require('./utils/cookGateway')
    const pair = await Promise.all([gateway.getClient(),gateway.getClient()])
    client = pair[0]
    check(client === pair[1], 'Concurrent login bootstrap must share one client')
    const runtime = client.runtime
    check(runtime.module.HEAPU8.buffer !== client.accountRuntime.module.HEAPU8.buffer, 'Independent heaps')
    stage('COOK_BOOTSTRAP_READY',{bits:runtime.module.wasmBits})
    const listener = {onSessionReady(){},onSessionResult(){},onSessionFrame(){return true},onSessionClosed(){}}
    const first = runtime.createSender(listener), second = runtime.createSender(listener)
    try {
      check(first.prepareGateway() === 0 && second.prepareGateway() === 0, 'Sender prepare failed')
      stage('SENDERS_PREPARED',{clients:runtime.clients})
    } finally { first.releaseGateway(); second.releaseGateway() }
    check(runtime.clients === 0, 'Sender release failed')
    const {NetInterfaceMessage} = require('./network/NetInterfaceMessage')
    const protocol = require('./cache/AccountProtocol')
    const message = new NetInterfaceMessage(runtime)
    try {
      client.account.setConnection(1,0)
      message.parse(client.account.copyState())
      const bytes = message.getValue(0,protocol.ACCOUNT_FIELD_AUTHENTICATED).bytes
      check(new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength).getInt32(0,true) === 0,'Initial C++ identity')
    } finally { message.dispose() }
    check(gateway.snapshot().userCategory === 'invalid', 'Initialization cannot grant an identity')
    stage('ACCOUNT_CPP_VERIFIED')
    report({stage:'PASS',finished:true,pass:true,SDKVersion:system.SDKVersion,platform:system.platform})
  } catch(error) { report({stage:'FAILED',finished:true,pass:false,error:String(error && (error.stack||error)).slice(0,4000)}) }
  finally { if (client) client.dispose() }
}
App({globalData:{},run})`)
  const cliEvents = []
  try {
    const log = fs.openSync(path.join(output, 'cli.log'), 'w')
    try {
      child = spawn(cliNode, [cli, 'auto', '--project', project, '--trust-project', '--auto-port', String(automationPort)],
        { windowsHide: true, stdio: ['ignore', log, log] })
    } finally { fs.closeSync(log) }
    child.once('error', error => finish({ pass: false, error: String(error) }))
    child.once('exit', code => {
      cliEvents.push({ code })
      if (code !== 0) finish({ pass: false, error: 'Official CLI failed: ' + code })
    })
    fs.writeFileSync(path.join(output, 'automation.json'), JSON.stringify({ automationPort, project }))
    const deadline = Date.now() + timeoutMs
    const attach = (async () => {
      while (!complete && Date.now() < deadline) {
        try {
          if (!mini) mini = await connectBounded('ws://127.0.0.1:' + automationPort, 1500, undefined, 5000)
          const state = await mini.evaluate(() => getApp().__cookWasmProbe)
          if (state && state.finished) { finish(state); return }
        } catch (error) {
          cliEvents.push({ error: error.message })
          if (mini) mini.disconnect()
          mini = null
        }
        if (!complete) await new Promise(resolve => setTimeout(resolve, 1000))
      }
    })()
    timer = setTimeout(() => finish({ pass: false, error: 'No final official WX runtime report within ' + timeoutMs + 'ms' }), timeoutMs)
    result = await completed
    complete = true
    await attach
  } finally {
    complete = true
    clearTimeout(timer)
    if (mini) mini.disconnect()
    if (child && child.exitCode == null) child.kill()
    server.closeAllConnections()
    await new Promise(resolve => server.close(resolve))
  }
  result = { ...result, telemetry, cliEvents, identity, project,
    host: 'Official WeChat developer tools; runtime execution requires actual reported stages',
    boundary: 'Real Cook bootstrap, WXWebAssembly, callbacks and independent Account heap; no business login or server connection' }
  fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify(result, null, 2))
  console.log(JSON.stringify({ pass: result.pass, stages: result.stages, error: result.error, project }))
  assert.equal(result.pass, true)
}
main().catch(error => { console.error(error.stack || String(error)); process.exitCode = 1 })
