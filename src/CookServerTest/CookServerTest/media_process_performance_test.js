'use strict'
const fs = require('node:fs')
const path = require('node:path')
const http = require('node:http')
const assert = require('node:assert/strict')
const crypto = require('node:crypto')
const { performance } = require('node:perf_hooks')
const { loadConfig } = require('../../CookWxTest/lib/config')
const { TestEnvironment } = require('../../CookWxTest/lib/environment')
const { TestHttpClient } = require('../../CookWxTest/lib/http')

function distribution(samples) {
  const sorted = [...samples].sort((a, b) => a - b)
  return { medianMs: sorted[Math.floor(sorted.length / 2)], p95Ms: sorted[Math.ceil(sorted.length * 0.95) - 1], samples }
}

function range(url, offset, expected, token) {
  assert.equal(url.hostname, '127.0.0.1')
  const began = performance.now()
  return new Promise((resolve, reject) => {
    const request = http.get(url, { headers: { Range: `bytes=${offset}-${offset + expected.length - 1}`, ...(token ? { Authorization: 'Bearer ' + token } : {}) } }, response => {
      const firstByteMs = performance.now() - began
      const chunks = []
      let bytes = 0
      response.on('data', chunk => {
        bytes += chunk.length
        if (bytes > expected.length) { response.destroy(new Error('Range response exceeds requested size')); return }
        chunks.push(chunk)
      })
      response.on('error', reject)
      response.on('end', () => {
        try {
          assert.equal(response.statusCode, 206)
          assert.ok(Buffer.concat(chunks).equals(expected), 'Range must match actual source bytes')
          resolve({ firstByteMs, milliseconds: performance.now() - began })
        } catch (error) { reject(error) }
      })
    })
    request.on('error', reject)
    request.setTimeout(15000, () => request.destroy(new Error('Range timeout')))
  })
}

async function measure(bin, output, split) {
  fs.mkdirSync(output)
  const report = { mode: split ? 'separate-media-process' : 'in-process-diagnostic-http' }
  const reporter = { runId: 'media-perf-' + Date.now() + '-' + process.pid, directory: output, report,
    event: value => console.log(value), save: () => fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify(report, null, 2)) }
  const stop = path.join(output, 'cook.stop')
  const config = { ...loadConfig(), serverRoot: bin, voiceProvider: 'windows_sapi', uniqueProject: true,
    serverArguments: ['--http-only', '--stop-file=' + stop, '--run-for-ms=300000'] }
  const env = new TestEnvironment(config, reporter, new AbortController().signal)
  const client = new TestHttpClient(config.serverPort)
  try {
    env.prepare()
    const ini = path.join(env.serverPath, 'CookServer.ini')
    fs.writeFileSync(ini, fs.readFileSync(ini, 'utf8').replace('[VideoHttp]\r\n', '[VideoHttp]\r\nEnabled=' + split + '\r\n') + '\r\n[VideoOptimize]\r\nEnabled=false\r\n')
    await env.startBackend()
    const user = await client.json('/api/auth/register', { body: { account: reporter.runId, password: crypto.randomBytes(16).toString('hex'), nickname: 'Media benchmark' } })
    const tts = () => client.json('/api/voice/tts', { token: user.token, body: { text: '测试语音。请把食材放入锅中翻炒。', gender: 'female' } })
    const began = performance.now()
    let voice = await tts()
    report.coldVoiceMs = performance.now() - began
    for (let attempts = 0; !voice.audioKey && attempts < 300; attempts++) {
      await new Promise(resolve => setTimeout(resolve, 100))
      voice = await tts()
    }
    assert.ok(voice.audioKey, JSON.stringify(voice))
    const voiceSamples = []
    for (let index = 0; index < 30; index++) {
      const started = performance.now()
      const cached = await tts()
      assert.ok(cached.audioKey)
      assert.equal(cached.audioKey, voice.audioKey)
      voiceSamples.push(performance.now() - started)
    }
    report.cachedVoice = distribution(voiceSamples)
    const source = fs.readFileSync(env.fixture)
    const url = split ? new URL((await client.json('/api/videos/playback?videoId=cook_000001', { token: user.token })).url)
      : new URL('http://127.0.0.1:' + config.serverPort + '/api/videos/file?videoId=cook_000001')
    await range(url, 0, source.subarray(0, 1024 * 1024), split ? '' : user.token)
    const transfers = []
    const started = performance.now()
    for (let round = 0; round < 4; round++) {
      const values = await Promise.all(Array.from({ length: 8 }, (_, index) => {
        const offset = ((round * 8 + index) * 1048576) % (source.length - 1048576)
        return range(url, offset, source.subarray(offset, offset + 1048576), split ? '' : user.token)
      }))
      transfers.push(...values)
    }
    const elapsed = performance.now() - started
    report.video = { readers: 8, requests: transfers.length, verifiedBytes: transfers.length * 1048576, elapsedMs: elapsed,
      mebibytesPerSecond: transfers.length * 1000 / elapsed,
      firstByte: distribution(transfers.map(value => value.firstByteMs)), completion: distribution(transfers.map(value => value.milliseconds)) }
    fs.writeFileSync(stop, '')
    await env.completed(env.children.find(item => item.name === 'cook-server').child, 30000)
    report.pass = true
    return report
  } finally { await env.stop(); reporter.save() }
}

async function main() {
  const options = Object.fromEntries(process.argv.slice(2).map(arg => { const i = arg.indexOf('='); assert.ok(i > 0); return [arg.slice(0, i), arg.slice(i + 1)] }))
  assert.deepEqual(Object.keys(options).sort(), ['--bin', '--output'])
  const output = path.resolve(options['--output'])
  assert.ok(!fs.existsSync(output)); fs.mkdirSync(output, { recursive: true })
  const report = { boundary: 'Localhost, warm OS file cache, actual legacy in-process HTTP vs production separate HTTP engine; not a pure IPC microbenchmark, phone, Internet or CDN test', runs: [] }
  for (const split of [false, true]) report.runs.push(await measure(path.resolve(options['--bin']), path.join(output, split ? 'split' : 'single'), split))
  fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify(report, null, 2))
  console.log(JSON.stringify(report.runs.map(run => ({ mode: run.mode, cachedVoice: run.cachedVoice.medianMs, videoMiBps: run.video.mebibytesPerSecond, firstByteMs: run.video.firstByte.medianMs })), null, 2))
}
main().catch(error => { console.error(error.stack); process.exitCode = 1 })