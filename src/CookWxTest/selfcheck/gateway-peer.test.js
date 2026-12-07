'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const os = require('node:os')
const path = require('node:path')
const { spawnSync } = require('node:child_process')
const vm = require('node:vm')
const { NetWxClient } = require('../../CookWx/network/NetWxClient')

// Controlled sender results test Cook's adapter only, not TLS or Account.
function fixture(t) {
  let listener, id = 9007199254740993n
  const sender = {
    generation: 1n, ready: true, cancelled: [], posted: [],
    gatewayReady() { return this.ready }, gatewayGeneration() { return this.generation },
    beginRequest() { return { result: 0, requestId: id++ } },
    postRequest(requestId, bytes) { this.posted.push(requestId); return 0 },
    cancelRequest(requestId) {
      this.cancelled.push(requestId)
      queueMicrotask(() => listener.onSessionResult(this.generation, requestId, 100, 61000, 4, new Uint8Array()))
      return 0
    },
    closeGateway() { this.ready = false },
    pollGateway() { return this.ready },
    releaseGateway() { this.generation = 0n; return 0 }
  }
  const client = new NetWxClient({ protocol: 3, runtime: { module: { NetSender: { instance: () => ({ createClient(runtime, value) { listener = value; return sender },
      pollGateway(value) { return value.pollGateway() ? 2 : 0 }, destroyClient(value) { return value.releaseGateway() } }) } } } })
  client.started = true
  t.after(() => { client.dispose(); clearTimeout(client.timer); client.timer = null; client.pump(); clearTimeout(client.timer) })
  return { client, sender, result: (...args) => listener.onSessionResult(...args) }
}

test('700 CookWx version scripts invoke only the matching CloudRebuild Wasm target', t => {
  const bash = process.env.COOK_TEST_BASH || (process.platform === 'win32' ? 'C:/Program Files/Git/bin/bash.exe' : '/bin/bash')
  if (!fs.existsSync(bash)) { t.skip('Bash unavailable'); return }
  const root = path.resolve(__dirname, '../../..')
  for (const mode of ['debug', 'release']) {
    const file = path.join(root, 'src/CookWx/version_' + mode + '.sh')
    for (const bits of ['', '32', '64']) {
      const run = spawnSync(bash, ['-e', file], { cwd: root, encoding: 'utf8', windowsHide: true,
        env: { ...process.env, CLOUD_REBUILD: 'echo', WASM_BIT: bits } })
      assert.equal(run.status, 0, run.stderr)
      assert.equal(run.stdout.trim(), 'CookWx wasm' + (bits || '32') + ' dll ' + mode + ' librely')
    }
  }
})

test('701 callback before post returns keeps the exact uint64 request and resolves once', async t => {
  const f = fixture(t)
  f.sender.postRequest = (id, bytes) => { f.result(1n, id, 100, 61000, 0, bytes); return 0 }
  const pending = f.client.request(100, 61000, Uint8Array.of(42))
  assert.deepEqual(pending.requestId, [1, 2097152])
  assert.deepEqual(await pending, Uint8Array.of(42))
  f.result(1n, 9007199254740993n, 100, 61000, 0, Uint8Array.of(99))
  assert.equal(f.client.callbacks.size, 0)
})

test('702 stale generation cannot consume a current request and wrong target cannot resolve it', async t => {
  for (const target of [[101, 61000], [100, 61001]]) {
    const f = fixture(t)
    const pending = f.client.request(100, 61000, Uint8Array.of(1))
    const id = f.sender.posted[0]
    f.result(0n, id, 100, 61000, 0, Uint8Array.of(9))
    assert.equal(f.client.callbacks.size, 1, 'old generation must leave the live association intact')
    const rejected = assert.rejects(pending, /target|目标|关联/i)
    f.result(1n, id, ...target, 0, Uint8Array.of(2))
    await rejected
    assert.equal(f.client.callbacks.size, 0)
  }
})

test('703 post rejection cancels once and preserves backpressure without replay', async t => {
  const f = fixture(t)
  let posts = 0
  f.sender.postRequest = () => { posts++; return -3 }
  await assert.rejects(f.client.request(100, 61000, Uint8Array.of(1)), { code: -3 })
  assert.equal(posts, 1)
  assert.equal(f.sender.cancelled.length, 1)
  assert.equal(f.client.callbacks.size, 0)
})

test('704 completion from the ended connection cannot succeed after replacement', async t => {
  const f = fixture(t)
  const pending = f.client.request(100, 61000, Uint8Array.of(1))
  const rejected = assert.rejects(pending, /connection|连接/i)
  f.sender.generation = 2n
  f.result(1n, f.sender.posted[0], 100, 61000, 0, Uint8Array.of(2))
  await rejected
  assert.equal(f.client.callbacks.size, 0)
})

test('705 unknown positive post result is not interpreted as successful admission', { timeout: 500 }, async t => {
  const f = fixture(t)
  f.sender.postRequest = () => 1
  await assert.rejects(f.client.request(100, 61000, Uint8Array.of(1)))
  assert.equal(f.sender.cancelled.length, 1)
})

test('706 test assembly uses unique directories and publishes its cache only after success', () => {
  let serial = 0, attempts = 0
  const destinations = []
  const file = path.resolve(__dirname, '../lib/wasmProject.js')
  const load = () => {
    const context = { module: { exports: {} }, __dirname: path.dirname(file),
      process: { pid: process.pid, env: { COOK_WASM_SDK_ROOT: path.dirname(file) } },
      require(name) {
        if (name === 'node:fs') return { mkdirSync() {}, mkdtempSync(prefix) { return prefix + (++serial) } }
        if (name === 'node:path') return path
        if (name === 'node:child_process') return { execFileSync(tool, args) {
          destinations.push(args[args.indexOf('--output') + 1]); if (++attempts === 1) throw new Error('controlled assembly failure')
        } }
        return { sdk: { configuration: 'release', bits: 32 } }
      } }
    vm.runInNewContext(fs.readFileSync(file, 'utf8'), context, { filename: file })
    return context.module.exports
  }
  const first = load()
  assert.throws(() => first.root(), /controlled assembly failure/)
  const recovered = first.root()
  assert.notEqual(destinations[0], recovered)
  assert.equal(first.root(), recovered)
  assert.equal(attempts, 2)
  assert.notEqual(load().root(), recovered, 'a different worker lifetime cannot reuse the previous project')
})

test('707 atomic directory swap tolerates bounded Windows locks and preserves permanent failures', () => {
  const script = `import importlib.util, pathlib, tempfile, types
from unittest import mock
root = pathlib.Path.cwd()
spec = importlib.util.spec_from_file_location('cook_assembly', root / 'src/CookWx/scripts/rebuild_CookWx.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
with tempfile.TemporaryDirectory(prefix='cook-assembly-') as temporary:
    source = pathlib.Path(temporary) / 'staging'
    target = pathlib.Path(temporary) / 'project'
    source.mkdir()
    (source / 'data.txt').write_text('complete')
    actual = module.os.replace
    calls = []
    def locked(first, second):
        calls.append((first, second))
        if len(calls) < 3:
            error = PermissionError('controlled sharing lock')
            error.winerror = 32
            raise error
        actual(first, second)
    with mock.patch.object(module, 'os', types.SimpleNamespace(name='nt', replace=locked)), mock.patch.object(module.time, 'sleep'):
        module.replace_directory(source, target)
    assert len(calls) == 3 and (target / 'data.txt').read_text() == 'complete'
    error = PermissionError('permanent denied')
    error.winerror = 5
    with mock.patch.object(module, 'os', types.SimpleNamespace(name='nt', replace=mock.Mock(side_effect=error))) as host, mock.patch.object(module.time, 'sleep'):
        try: module.replace_directory(source, target)
        except PermissionError: pass
        else: raise AssertionError('permanent failure was hidden')
        assert host.replace.call_count == 6 and (target / 'data.txt').read_text() == 'complete'
    with mock.patch.object(module, 'os', types.SimpleNamespace(name='nt', replace=mock.Mock(side_effect=OSError('other failure')))) as host:
        try: module.replace_directory(source, target)
        except OSError: pass
        else: raise AssertionError('unexpected error was hidden')
        assert host.replace.call_count == 1`
  const root = path.resolve(__dirname, '../../..')
  const result = spawnSync(process.env.CLOUD_REBUILD_PYTHON || 'python', ['-B', '-c', script],
    { cwd: root, windowsHide: true, encoding: 'utf8' })
  assert.equal(result.status, 0, result.stderr)
})

test('708 missing native SDK stops all three projects before dependency generation', { timeout: 15000 }, t => {
  const msbuild = 'C:/Program Files (x86)/MSBuild/12.0/Bin/amd64/MSBuild.exe'
  if (!fs.existsSync(msbuild)) { t.skip('VS2013 MSBuild unavailable'); return }
  const root = path.resolve(__dirname, '../../..')
  const parent = path.resolve(__dirname, '../../temp/CookWxTest')
  fs.mkdirSync(parent, { recursive: true })
  const owned = fs.mkdtempSync(path.join(parent, 'sdk-check-'))
  const sdk = path.join(owned, 'missing-sdk')
  try {
    for (const file of ['src/CookServer/CookServer/CookServer.vcxproj', 'src/CookServer/CookServer/CookHttpServer.vcxproj',
      'src/CookServerTest/CookServerTest/CookServerTest.vcxproj']) {
      const result = spawnSync(msbuild, [file, '/t:Build', '/m:1', '/nologo', '/v:minimal',
        '/p:Configuration=Release', '/p:Platform=x64', '/p:StandaloneBuildRoot=' + sdk + '/',
        '/p:OutDir=' + owned + '/bin/', '/p:IntDir=' + owned + '/obj/'], { cwd: root, windowsHide: true, encoding: 'utf8' })
      assert.notEqual(result.status, 0, file)
      assert.match(result.stdout + result.stderr, /version/)
      assert.equal(fs.existsSync(sdk), false, 'VS must not populate the missing dependency SDK')
    }
  } finally {
    assert.ok(owned.startsWith(parent + path.sep))
    fs.rmSync(owned, { recursive: true, force: true })
  }
})
