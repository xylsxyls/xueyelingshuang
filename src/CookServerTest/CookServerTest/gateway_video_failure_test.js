'use strict'
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const { execFileSync } = require('node:child_process')
const { until } = require('../../CookWxTest/lib/wait')

// Use only the disposable resources/database owned by this integration batch.
async function run(client, reporter, environment) {
  const owned = path.resolve(__dirname, '../../temp/CookWxTest') + path.sep
  const resources = path.resolve(environment.resourcePath)
  assert.ok(resources.startsWith(owned), 'Refuse to change resources outside an isolated test batch')
  const original = path.join(resources, 'video/cook_000001.mp4')
  const backup = path.join(reporter.directory, 'original-before-invalid-fixture.mp4')
  const status = async () => {
    const response = await client.request({ url: '/api/videos/processing', data: { videoId: 'cook_000001' } })
    assert.equal(response.statusCode, 200)
    return response.data
  }
  assert.equal((await status()).ready, true)
  fs.copyFileSync(original, backup)
  let failed
  try {
    fs.writeFileSync(original, 'invalid media fixture for UTF-8 failure persistence')
    await until(async () => { failed = await status(); return failed.processingState === 'failed' }, 'invalid video failure record', 20000)
    assert.equal(failed.ready, false)
    assert.equal(failed.url, undefined)
    assert.equal(failed.message, '视频格式、时长或尺寸不符合处理范围')
    const config = environment.config
    const rows = execFileSync(path.join(config.mysqlHome, 'bin/mysql.exe'), ['--no-defaults', '--host=127.0.0.1',
      '--port=' + config.mysqlPort, '--user=root', '--default-character-set=utf8mb4', '--batch', '--skip-column-names',
      '--execute=SELECT HEX(recordValue) FROM cook_wx_test.cook_video_optimization'],
    { encoding: 'utf8', timeout: 15000, windowsHide: true }).trim().split(/\r?\n/).filter(Boolean).map(hex => {
      const bytes = Buffer.from(hex, 'hex')
      const text = bytes.toString('utf8')
      assert.ok(Buffer.from(text, 'utf8').equals(bytes), 'MySQL record contains invalid UTF-8 bytes')
      return JSON.parse(text)
    })
    const stored = rows.find(row => row.state === 'failed' && String(row.source).replace(/\\/g, '/').endsWith('/video/cook_000001.mp4'))
    assert.ok(stored, 'The actual failed job must be persisted in MySQL')
    assert.equal(stored.message, failed.message)
    assert.ok(Number(stored.retryAt) > Date.now() / 1000)
    const repeated = await Promise.all(Array.from({ length: 8 }, status))
    assert.ok(repeated.every(value => value.processingState === 'failed' && value.message === stored.message && !value.url))
    reporter.report.cases.push({ name: '962 malformed video returns readable Chinese and persists the same UTF-8 failure/backoff in actual MySQL', pass: true })
    reporter.save()
  } finally {
    fs.copyFileSync(backup, original)
  }
  await until(async () => (await status()).ready, 'restored original adopts its verified output', 30000)
  reporter.report.cases.push({ name: '963 restoring the isolated source recovers playback after a persisted failure', pass: true })
  reporter.save()
}
module.exports = { run }