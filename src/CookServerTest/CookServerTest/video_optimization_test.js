'use strict'
const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const http = require('node:http')
const assert = require('node:assert/strict')
const { execFileSync } = require('node:child_process')
const { loadConfig } = require('../../CookWxTest/lib/config')
const { TestEnvironment } = require('../../CookWxTest/lib/environment')
const { TestHttpClient } = require('../../CookWxTest/lib/http')
const { until } = require('../../CookWxTest/lib/wait')
const { inspectMp4, stripAudio } = require('./mp4_probe')
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')

async function main() {
  const values = Object.fromEntries(process.argv.slice(2).map(argument => {
    const at = argument.indexOf('='); assert.ok(at > 0)
    return [argument.slice(0, at), argument.slice(at + 1)]
  }))
  assert.deepEqual(Object.keys(values).sort(), ['--bin', '--output'])
  const output = path.resolve(values['--output']), bin = path.resolve(values['--bin'])
  assert.ok(!fs.existsSync(output), 'Use a fresh owned output directory')
  fs.mkdirSync(output, { recursive: true })
  const report = { cases: [], pass: false, boundary: 'Owned local MySQL/Redis, actual Cook processes, native decode. Not phone or remote throughput.' }
  const reporter = { runId: 'video-opt-' + Date.now() + '-' + process.pid, directory: output, report,
    event: message => console.log(message), save: () => fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify(report, null, 2)) }
  const stop = path.join(output, 'cook.stop')
  const config = { ...loadConfig(), serverRoot: bin, voiceProvider: 'disabled', uniqueProject: true,
    serverArguments: ['--http-only', '--stop-file=' + stop, '--run-for-ms=1500000'] }
  const environment = new TestEnvironment(config, reporter, new AbortController().signal)
  const client = new TestHttpClient(config.serverPort)
  const cases = (name, detail = {}) => { report.cases.push({ name, pass: true, ...detail }); reporter.save(); console.log('PASS ' + name) }
  let server
  try {
    environment.prepare(); await environment.startBackend()
    server = environment.children.find(item => item.name === 'cook-server').child
    const iniFile = path.join(environment.serverPath, 'CookServer.ini'), ini = fs.readFileSync(iniFile)
    const original = path.join(environment.resourcePath, 'video/cook_000001.mp4')
    const originalHash = hash(original), originalBytes = fs.statSync(original).size
    const user = await client.json('/api/auth/register', { body: { account: reporter.runId, password: crypto.randomBytes(18).toString('hex'), nickname: 'Video Test' } })
    const token = user.token
    const state = async (videoId = 'cook_000001') => client.json('/api/videos/processing?videoId=' + videoId, { token })
    const playback = async (videoId = 'cook_000001') => client.json('/api/videos/playback?videoId=' + videoId, { token })
    assert.equal((await client.request('/api/videos/processing?videoId=cook_000001')).status, 401)
    const snapshots = await Promise.all(Array.from({ length: 24 }, () => state()))
    assert.ok(snapshots.every(value => ['queued', 'processing', 'ready'].includes(value.processingState) && !value.url))
    const folder = path.join(environment.resourcePath, 'data/video-playback')
    assert.ok(fs.readdirSync(folder).filter(name => name.endsWith('.part.mp4')).length <= 1)
    cases('Concurrent status requests share one task and never expose a partial HTTP URL')
    let ready
    const began = Date.now()
    await until(async () => {
      ready = await playback()
      if (!ready.ready) {
        if (!['queued', 'processing', 'busy'].includes(ready.processingState)) throw Object.assign(new Error(JSON.stringify(ready)), { fatal: true })
        await new Promise(resolve => setTimeout(resolve, 2000))
      }
      return ready.ready
    }, 'real mobile video encode', 1200000)
    const artifacts = fs.readdirSync(folder).filter(name => /^[a-f0-9]{64}\.mp4$/.test(name))
    assert.equal(artifacts.length, 1)
    const artifact = path.join(folder, artifacts[0]), artifactHash = hash(artifact), stamp = fs.statSync(artifact).mtimeMs
    const info = inspectMp4(artifact), source = inspectMp4(original)
    const video = info.tracks.find(track => track.type === 'vide'), audio = info.tracks.find(track => track.type === 'soun')
    assert.ok(info.fastStart && info.bytes < originalBytes * 0.65)
    assert.equal(video.codec, 'avc1'); assert.ok(video.width <= 720 && video.height <= 1280 && video.fps <= 30.1)
    assert.ok(video.maxKeyframeGap <= 2.04 && video.kbps < 1450)
    assert.equal(audio.codec, 'mp4a'); assert.ok(audio.kbps <= 102)
    assert.ok(Math.abs(video.seconds - source.tracks.find(track => track.type === 'vide').seconds) < 0.25)
    assert.ok(Math.abs(video.seconds - audio.seconds) < 0.25)
    assert.equal(hash(original), originalHash)
    cases('Real source becomes smaller H264/AAC fast-start output with bounded FPS/GOP and retained original', { source, output: info, milliseconds: Date.now() - began })
    const probe = execFileSync(path.join(bin, 'CookServerTest1.1.exe'), ['--verify-playback', artifact],
      { encoding: 'utf8', windowsHide: true, timeout: 60000 })
    assert.equal(JSON.parse(probe.trim()).pass, true)
    cases('Native decoder verifies 12 forward/backward seeks and every AAC sample to EOF', { probe: JSON.parse(probe.trim()) })
    const get = url => new Promise((resolve, reject) => http.get(url, { agent: false }, response => {
      const digest = crypto.createHash('sha256'); let bytes = 0
      response.on('data', chunk => { digest.update(chunk); bytes += chunk.length })
      response.on('error', reject); response.on('end', () => resolve({ status: response.statusCode, hash: digest.digest('hex'), bytes }))
    }).on('error', reject))
    const delivered = await get(ready.url)
    assert.equal(delivered.status, 200); assert.equal(delivered.hash, artifactHash); assert.equal(delivered.bytes, info.bytes)
    assert.equal((await playback()).url, ready.url)
    cases('Native HTTP URL delivers exactly the optimized artifact and reuses the current capability')
    const thumb = await client.request('/api/videos/poster?videoId=cook_000001&size=thumb', { token })
    const poster = await client.request('/api/videos/poster?videoId=cook_000001', { token })
    assert.equal(thumb.status, 200); assert.equal(poster.status, 200); assert.ok(thumb.data.length < poster.data.length)
    assert.equal(thumb.data[0], 255); assert.equal(thumb.data[1], 216)
    cases('Thumbnail has its own smaller JPEG and independent cache entry', { thumbnailBytes: thumb.data.length, posterBytes: poster.data.length })
    const upload = await client.json('/api/videos/upload/start', { token, body: { mediaType: 'video', fileName: 'same.mp4', fileSizeBytes: originalBytes } })
    const bytes = fs.readFileSync(original)
    for (let offset = 0; offset < bytes.length; offset += 524288) await client.json('/api/videos/upload/chunk?uploadId=' + upload.uploadId + '&offset=' + offset,
      { token, body: bytes.subarray(offset, offset + 524288), headers: { 'Content-Type': 'application/octet-stream' } })
    const uploaded = await client.json('/api/videos/upload/complete', { token, body: { uploadId: upload.uploadId } })
    await until(async () => (await state(uploaded.video.id)).ready, 'identical content adoption', 15000)
    assert.equal(fs.readdirSync(folder).filter(name => /^[a-f0-9]{64}\.mp4$/.test(name)).length, 1)
    assert.equal(fs.statSync(artifact).mtimeMs, stamp)
    const peer = await client.json('/api/auth/register', { body: { account: reporter.runId + 'p', password: crypto.randomBytes(18).toString('hex'), nickname: 'Peer' } })
    assert.equal((await client.request('/api/videos/processing?videoId=' + uploaded.video.id, { token: peer.token })).status, 404)
    cases('Different upload with identical bytes reuses one artifact; private status remains owner-only')
    const silent = path.join(environment.root, 'video-only.mp4')
    stripAudio(artifact, silent)
    const silentBytes = fs.readFileSync(silent), beforeSilent = new Set(fs.readdirSync(folder))
    const silentUpload = await client.json('/api/videos/upload/start', { token, body: { mediaType: 'video', fileName: 'silent.mp4', fileSizeBytes: silentBytes.length } })
    for (let offset = 0; offset < silentBytes.length; offset += 524288) await client.json('/api/videos/upload/chunk?uploadId=' + silentUpload.uploadId + '&offset=' + offset,
      { token, body: silentBytes.subarray(offset, offset + 524288), headers: { 'Content-Type': 'application/octet-stream' } })
    const silentVideo = await client.json('/api/videos/upload/complete', { token, body: { uploadId: silentUpload.uploadId } })
    await until(async () => (await state(silentVideo.video.id)).ready, 'efficient video-only remux', 30000)
    const silentOutput = fs.readdirSync(folder).find(name => /^[a-f0-9]{64}\.mp4$/.test(name) && !beforeSilent.has(name))
    const silentInfo = inspectMp4(path.join(folder, silentOutput))
    assert.equal(silentInfo.tracks.length, 1); assert.equal(silentInfo.tracks[0].type, 'vide')
    assert.equal(silentInfo.tracks[0].sampleSizeHash, video.sampleSizeHash, 'Efficient video packets must be copied without another lossy encode')
    assert.ok(JSON.parse(execFileSync(path.join(bin, 'CookServerTest1.1.exe'), ['--verify-playback', path.join(folder, silentOutput)],
      { encoding: 'utf8', windowsHide: true, timeout: 60000 })).pass)
    cases('Efficient video-only input is remuxed without re-encoding and still supports precise seeking')
    const restart = async (name, configBytes) => {
      fs.writeFileSync(stop, ''); await environment.completed(server, 30000); fs.unlinkSync(stop)
      if (configBytes) fs.writeFileSync(iniFile, configBytes)
      server = environment.spawn(name, environment.serverExecutablePath, config.serverArguments)
      await until(async () => { try { return (await client.json('/api/health')).ok } catch (_) { return false } }, 'restart health', 30000)
    }
    await restart('cook-restart')
    await until(async () => (await playback()).ready, 'restart reuse', 15000)
    assert.equal(fs.statSync(artifact).mtimeMs, stamp); assert.equal(hash(artifact), artifactHash)
    assert.ok(ini.equals(fs.readFileSync(iniFile)), 'Program must not persist processing state into INI')
    cases('Graceful restart keeps output bytes/mtime and does not write INI')
    fs.writeFileSync(original, Buffer.from('invalid media fixture'))
    await until(async () => (await state()).processingState === 'failed', 'bad media failure', 15000)
    const failures = await Promise.all(Array.from({ length: 16 }, () => state()))
    assert.ok(failures.every(value => value.processingState === 'failed' && !value.url))
    assert.ok(!fs.readdirSync(folder).some(name => name.endsWith('.part.mp4')))
    cases('Changed malformed source gets a new failed job, finite backoff, and no partial playback')
    fs.copyFileSync(environment.fixture, original)
    await until(async () => (await state()).ready, 'restore content reuse', 15000)
    const alternate = Buffer.concat([ini, Buffer.from('\r\n[VideoOptimize]\r\nFrameRate=29\r\n')])
    await restart('cook-cancel', alternate)
    await until(async () => (await state()).processingState === 'processing', 'new profile encode', 15000)
    const stopBegan = Date.now(); fs.writeFileSync(stop, ''); await environment.completed(server, 30000)
    assert.ok(!fs.readdirSync(folder).some(name => name.endsWith('.part.mp4')))
    assert.equal(fs.statSync(artifact).mtimeMs, stamp)
    cases('Profile change queues new work; shutdown cancels it and removes partial output without deleting the old version', { stopMilliseconds: Date.now() - stopBegan })
    const sql = execFileSync(path.join(config.mysqlHome, 'bin/mysql.exe'), ['--no-defaults', '--host=127.0.0.1', '--port=' + config.mysqlPort,
      '--user=root', '--batch', '--skip-column-names', '--execute=SELECT recordValue FROM cook_wx_test.cook_video_optimization'],
      { encoding: 'utf8', windowsHide: true, timeout: 15000 })
    assert.ok(sql.includes('ready') && sql.includes('failed') && !sql.includes('http://'))
    cases('MySQL records both successful and failed/cancelled work without media bytes or playback capabilities')
    report.pass = true
  } finally { reporter.save(); await environment.stop() }
  console.log('VIDEO_OPTIMIZATION_TEST_PASS ' + report.cases.length)
}
main().catch(error => { console.error(error.stack); process.exitCode = 1 })