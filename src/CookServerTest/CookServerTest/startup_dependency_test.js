'use strict'

const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const net = require('node:net')
const { spawnSync } = require('node:child_process')
const { TestEnvironment, portFree } = require('../../CookWxTest/lib/environment')
const { until } = require('../../CookWxTest/lib/wait')
const defaults = require('../../CookWxTest/config.example.json')

async function main() {
  const repo = path.resolve(__dirname, '../../..')
  const release = path.join(repo, 'common/CookServer')
  const bin = path.resolve(process.argv[2] || release)
  const config = { ...defaults, gatewayOnly: true, mysqlPort: 33841, redisPort: 6379, serverPort: 15984,
    tempRoot: path.join(repo, 'src/temp/CookServerTest') }
  fs.mkdirSync(config.tempRoot, { recursive: true })
  const root = fs.mkdtempSync(path.join(config.tempRoot, 'boot-'))
  const env = new TestEnvironment(config, { directory: root, runId: path.basename(root), event: console.log }, new AbortController().signal)
  for (const subdir of ['mysql/tmp', 'mysql/data', 'redis', 'server']) fs.mkdirSync(path.join(root, subdir), { recursive: true })
  for (const name of ['CookServer1.1.exe', 'CookHttpServer1.1.exe']) fs.copyFileSync(path.join(bin, name), path.join(env.serverPath, name))
  const text = fs.readFileSync(path.join(release, 'CookServer.ini'), 'utf8')
  assert.match(text, /\[MySQL\][^[]*Port=33841\b/)
  assert.match(text, /\[Redis\][^[]*Home=C:\\redis-8\.10\.3\b/)
  // Keep the shipped endpoints and process detection. Every data path belongs to this run.
  const ini = text.replace(/^ResourceRoot=.*$/m, () => 'ResourceRoot=' + env.resourcePath)
    .replace(/^ListenHost=.*$/gm, 'ListenHost=127.0.0.1')
    .replace(/^Port=5208$/m, 'Port=15985').replace(/^StartCommand=.*$/gm, 'StartCommand=cook-test-must-not-launch.exe')
    .replace(/^WaitTimeoutMilliseconds=.*$/m, 'WaitTimeoutMilliseconds=2500')
    .replace(/^Password=.*$/gm, 'Password=')
  const cfg = path.join(env.serverPath, 'CookServer.ini')
  const stop = path.join(root, 'gateway.stop')
  const cookStop = path.join(root, 'cook.stop')
  const waitReady = (child, name, pattern) => until(() => {
    const log = fs.readFileSync(path.join(root, name + '.log'), 'utf8')
    if (child.exitCode != null || child.spawnError) throw Object.assign(new Error(name + ' exited: ' + log.slice(-700)), { fatal: true })
    return pattern.test(log)
  }, name + ' ready', 45000)
  try {
    await portFree(15985)
    await portFree(35997)
    await env.startBackend()
    fs.writeFileSync(cfg, ini.replace('Port=33841', 'Port=35997'))
    const began = Date.now()
    const failed = spawnSync(env.serverExecutablePath, [], { encoding: 'utf8', timeout: 10000, windowsHide: true, cwd: env.serverPath })
    assert.equal(failed.status, 1, failed.stderr)
    assert.match(failed.stderr, /COOK_START_FAILED dependency=MySQL endpoint=127\.0\.0\.1:35997 timeoutMs=2500/)
    const elapsed = Date.now() - began
    assert.ok(elapsed >= 2400 && elapsed < 4500, 'wrong-port elapsed ms=' + elapsed)
    fs.writeFileSync(cfg, ini)
    const gateway = env.spawn('gateway', path.join(repo, 'common/NetServerManager/NetServerManager1.2.exe'),
      ['--protocol=3', '--listen=127.0.0.1', '--port=0', '--identity-directory=' + path.join(root, 'identity'), '--stop-file=' + stop])
    await waitReady(gateway, 'gateway', /GATEWAY_READY port=/)
    const occupied = net.createServer()
    await new Promise((resolve, reject) => {
      occupied.once('error', reject)
      occupied.listen(15985, '127.0.0.1', resolve)
    })
    try {
      const blocked = spawnSync(env.serverExecutablePath, ['--gateway-pid=' + gateway.pid], {
        encoding: 'utf8', timeout: 45000, windowsHide: true, cwd: env.serverPath })
      assert.equal(blocked.status, 1, blocked.error || blocked.stderr)
      assert.match(blocked.stderr, /COOK_START_FAILED media HTTP: listen 127\.0\.0\.1:15985: EADDRINUSE \(-?\d+\)/)
      assert.equal(fs.readdirSync(path.join(env.resourcePath, 'data/video-http')).length, 0, 'private startup files left behind')
    } finally {
      await new Promise(resolve => occupied.close(resolve))
    }
    const cook = env.spawn('cook', env.serverExecutablePath, ['--gateway-pid=' + gateway.pid, '--stop-file=' + cookStop])
    await waitReady(cook, 'cook', /COOK_VIDEO_HTTP_READY port=15985/)
    await waitReady(cook, 'cook', /COOK_GATEWAY_READY endpoint=[1-9]/)
    if (process.platform === 'win32') {
      const mediaPid = Number(/COOK_VIDEO_HTTP_READY port=15985 pid=(\d+)/.exec(fs.readFileSync(path.join(root, 'cook.log'), 'utf8'))[1])
      const counters = spawnSync('powershell.exe', ['-NoProfile', '-Command',
        'Get-Process -Id ' + cook.pid + ',' + mediaPid +
        ' -ErrorAction Stop | Select-Object ProcessName,PrivateMemorySize64,WorkingSet64,@{N="Threads";E={$_.Threads.Count}},' +
        '@{N="ModuleCount";E={$_.Modules.Count}},@{N="VendorModules";E={($_.Modules.ModuleName | Where-Object { $_ -match "^(libmysql|MysqlCpp|HiRedis|avcodec-.*|avformat-.*|avutil-.*|swresample-.*|swscale-.*|libssl-.*|libcrypto-.*)\\.dll$" }) -join ","}} | ConvertTo-Json -Compress'],
        { encoding: 'utf8', windowsHide: true, timeout: 10000 })
      assert.equal(counters.status, 0, counters.stderr)
      const rows = JSON.parse(counters.stdout.trim())
      assert.equal(rows.length, 2)
      for (const row of rows) {
        assert.ok(row.ModuleCount > 0, row.ProcessName)
        assert.equal(row.VendorModules, '', row.ProcessName)
      }
      console.log('Cook processes at ready: ' + JSON.stringify(rows))
    }
    fs.writeFileSync(cookStop, '')
    await env.completed(cook, 15000)
    console.log('PASS wrong-port ms=' + elapsed + ', media port conflict reported, port released, media ready, gateway ready, CookServer exit=0')
  } finally {
    try { fs.writeFileSync(stop, '') } finally { await env.stop() }
    const owned = fs.realpathSync(root)
    if (path.dirname(owned) === fs.realpathSync(config.tempRoot) && path.basename(owned).startsWith('boot-') &&
        env.children.every(({ child }) => child.exitCode != null || child.signalCode != null)) {
      fs.rmSync(owned, { recursive: true })
    }
  }
}

main().catch(error => { console.error(error); process.exitCode = 1 })
