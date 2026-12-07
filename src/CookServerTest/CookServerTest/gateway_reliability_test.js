'use strict'
const assert = require('node:assert/strict')
const net = require('node:net')
const { performance } = require('node:perf_hooks')
const { until } = require('../../CookWxTest/lib/wait')

async function run(client, reporter) {
  const request = async options => {
    const result = await client.request(options)
    assert.equal(result.statusCode, 200)
    return result
  }
  const first = await request({ url: '/api/diagnostics/network' })
  assert.equal(first.data.ok, true)
  assert.equal(first.data.scope, 'media-http')
  assert.ok(Number(first.data.sentBytes) > 0, 'actual HTTP bytes were not counted')
  assert.ok(first.data.capacityKbps >= 0)
  assert.ok(!/password|authorization|capability|[a-z]:[\\/]/i.test(JSON.stringify(first.data)))
  const recipes = (await request({ url: '/api/recipes' })).data.recipes.filter(item => item.owned || item.priceType === 'free').slice(0, 2)
  assert.ok(recipes.length)
  const samples = []
  for (let repeat = 0; repeat < 6; repeat++) {
    const began = performance.now()
    const results = await Promise.all([
      request({ url: '/api/plan/preview', method: 'POST', data: { recipeIds: recipes.map(item => item.id), summaryOnly: true, stoveCount: 2 } }),
      request({ url: '/api/account' }),
      request({ url: '/api/videos/poster?videoId=cook_000001&size=thumb', fileInfo: true })
    ])
    assert.equal(results[0].data.ok, true)
    for (const result of results) {
      const header = result.header || {}
      assert.match(String(header['X-Cook-Work-Ms']), /^\d+$/)
      assert.match(String(header['X-Cook-Queue-Ms']), /^\d+$/)
    }
    samples.push({ elapsedMs: performance.now() - began, planWorkMs: Number(results[0].header['X-Cook-Work-Ms']),
      planQueueMs: Number(results[0].header['X-Cook-Queue-Ms']), posterBytes: results[2].bytes.length })
    assert.equal(client.snapshot().connected, true)
  }
  reporter.report.cases.push({ name: '955 6 rounds plan/account/thumbnail concurrency with independent server timing and current identity', pass: true, samples })
  const playback = (await request({ url: '/api/videos/playback', data: { videoId: 'cook_000001' } })).data
  assert.equal(playback.ready, true)
  const address = new URL(playback.url)
  let closed = false
  const socket = net.createConnection({ host: address.hostname, port: Number(address.port) })
  socket.on('error', () => {})
  socket.on('close', () => { closed = true })
  try {
    await new Promise((resolve, reject) => { socket.once('connect', resolve); socket.once('error', reject) })
    // Deliberately leave a single owned connection with an incomplete header.
    socket.write('GET /video/')
    const during = await request({ url: '/api/diagnostics/network' })
    assert.ok(during.data.connections >= 1)
    await until(() => closed, 'HTTP idle reader was reclaimed', 20000)
    const after = await request({ url: '/api/diagnostics/network' })
    assert.ok(Number(after.data.idleCloses) > Number(first.data.idleCloses))
    assert.equal(client.snapshot().connected, true)
    reporter.report.cases.push({ name: '956 HTTP stalled-header timeout is observable and leaves gateway identity usable', pass: true,
      before: first.data, after: after.data })
  } finally { socket.destroy() }
  reporter.save()
}
module.exports = { run }