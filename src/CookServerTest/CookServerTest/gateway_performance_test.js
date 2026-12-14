'use strict'
const assert = require('node:assert/strict')
const http = require('node:http')
const { performance } = require('node:perf_hooks')

function distribution(values) {
  const sorted = values.slice().sort((a, b) => a - b)
  return { count: sorted.length, median: sorted[Math.floor(sorted.length / 2)], p95: sorted[Math.ceil(sorted.length * 0.95) - 1] }
}

async function run(client, reporter) {
  const baseline = process.env.COOK_PERF_BASELINE === '1'
  const request = async options => {
    const began = performance.now()
    const response = await client.request(options)
    assert.equal(response.statusCode, 200)
    assert.equal(response.data.ok, true)
    return { response, milliseconds: performance.now() - began }
  }
  const full = (await request({ url: '/api/recipes' })).response
  const compact = (await request({ url: '/api/recipes', data: { groups: 0 } })).response
  for (const field of ['recipes', 'categories']) assert.deepEqual(compact.data[field], full.data[field], field)
  const fullAccount = { ...full.data.account }, compactAccount = { ...compact.data.account }
  for (const account of [fullAccount, compactAccount]) {
    assert.ok(Number(account.serverUtc) > 0, 'Each response includes its own fresh Account verification time')
    delete account.serverUtc
  }
  assert.deepEqual(compactAccount, fullAccount, 'Persistent account fields and entitlement must agree')
  assert.ok(Array.isArray(full.data.categoryGroups))
  const fullBytes = Buffer.byteLength(JSON.stringify(full.data))
  const compactBytes = Buffer.byteLength(JSON.stringify(compact.data))
  if (!baseline) {
    assert.equal(Object.hasOwn(compact.data, 'categoryGroups'), false)
    assert.ok(compactBytes < fullBytes, 'The selected transport must omit redundant grouped copies')
  }
  reporter.report.cases.push({ name: '970 compact catalogue preserves ordering, ownership, personalization and legacy groups',
    pass: true, baselineOnly: baseline, fullBytes, compactBytes })

  const playback = (await request({ url: '/api/videos/playback', data: { videoId: 'cook_000001' } })).response.data
  assert.equal(playback.ready, true)
  const address = new URL(playback.url)
  assert.equal(address.hostname, '127.0.0.1', 'Never load a public server in an isolated pressure test')
  const range = (first, size) => new Promise((resolve, reject) => {
    const began = performance.now()
    const pending = http.get(address, { agent: false, headers: { Range: `bytes=${first}-${first + size - 1}` } }, response => {
      const firstByteMs = performance.now() - began
      const chunks = []; let received = 0
      response.on('data', bytes => {
        received += bytes.length
        if (received > size) { response.destroy(new Error('Unbounded HTTP range')); return }
        chunks.push(bytes)
      })
      response.on('error', reject)
      response.on('end', () => {
        try {
          assert.equal(response.statusCode, 206)
          assert.equal(received, size)
          resolve({ bytes: Buffer.concat(chunks), firstByteMs, milliseconds: performance.now() - began })
        } catch (error) { reject(error) }
      })
    })
    pending.on('error', reject)
    pending.setTimeout(15000, () => pending.destroy(new Error('Pressure HTTP timeout')))
  })
  const reference = (await range(0, 1048576)).bytes
  // Time the authenticated control requests independently of the media transfer.
  for (const [name, options] of [
    ['segment lease', { url: '/api/videos/playback', data: { videoId: 'cook_000001', mode: 'segments', segmentIndex: 0, initialSeconds: 3, nextSeconds: 5 } }],
    ['thumbnail lease', { url: '/api/videos/poster', data: { videoId: 'cook_000001', size: 'thumb', delivery: 'http' } }],
    ['video detail', { url: '/api/videos/detail', data: { videoId: 'cook_000001' } }]
  ]) {
    const first = await request(options)
    const detail = options.url === '/api/videos/detail'
    if (detail) assert.equal(first.response.data.item.id, 'cook_000001')
    else assert.equal(new URL(first.response.data.url).hostname, '127.0.0.1')
    const work = [], queue = [], elapsed = []
    for (let i = 0; i < 32; ++i) {
      const sample = await request(options)
      if (detail) assert.equal(sample.response.data.item.id, first.response.data.item.id)
      else assert.equal(sample.response.data.url, first.response.data.url)
      const header = sample.response.header
      const waiting = Number(header['X-Cook-Queue-Ms'])
      const execution = Number(header['X-Cook-Work-Ms'])
      assert.ok(Number.isFinite(waiting) && Number.isFinite(execution))
      if (!baseline) assert.equal(Number(header['X-Cook-Admission-Ms']) + Number(header['X-Cook-Dispatch-Ms']), waiting)
      work.push(execution)
      queue.push(waiting)
      elapsed.push(sample.milliseconds)
    }
    reporter.report.cases.push({ name: '972 ' + name, pass: true, firstWorkMs: Number(first.response.header['X-Cook-Work-Ms']),
      hotWorkMs: distribution(work), maxHotWorkMs: Math.max(...work), hotWorkOver10Ms: work.filter(ms => ms > 10).length,
      hotQueueMs: distribution(queue), wallMs: distribution(elapsed) })
  }
  const recipes = full.data.recipes.filter(item => item.accessible).slice(0, 2).map(item => item.id)
  assert.ok(recipes.length)
  const identity = client.snapshot().userId
  const rpcs = [], media = [], work = [], queue = []
  const routes = [
    { url: '/api/account' },
    { url: '/api/recipes', data: { groups: 0 } },
    { url: '/api/plan/preview', method: 'POST', data: { recipeIds: recipes, summaryOnly: true, stoveCount: 2 } }
  ]
  const rpcReaders = Array.from({ length: 4 }, (_, reader) => (async () => {
    for (let index = 0; index < 20; index++) {
      const sample = await request(routes[(index + reader) % routes.length])
      rpcs.push(sample.milliseconds)
      work.push(Number(sample.response.header['X-Cook-Work-Ms']))
      queue.push(Number(sample.response.header['X-Cook-Queue-Ms']))
      assert.equal(client.snapshot().userId, identity)
      assert.equal(client.snapshot().connected, true)
    }
  })())
  const httpReaders = Array.from({ length: 8 }, (_, reader) => (async () => {
    for (let index = 0; index < 12; index++) {
      const start = (reader * 123457 + index * 234569) % (reference.length - 32768)
      const sample = await range(start, 32768)
      assert.deepEqual(sample.bytes, reference.subarray(start, start + 32768))
      media.push(sample)
    }
  })())
  await Promise.all([...rpcReaders, ...httpReaders])
  assert.ok(work.every(Number.isFinite) && queue.every(Number.isFinite))
  reporter.report.cases.push({ name: '971 80 authenticated mixed RPCs with 96 exact HTTP ranges from eight readers', pass: true,
    baselineOnly: baseline, rpcMs: distribution(rpcs), workMs: distribution(work), maxWorkMs: Math.max(...work),
    workOver10Ms: work.filter(ms => ms > 10).length, queueMs: distribution(queue),
    firstByteMs: distribution(media.map(item => item.firstByteMs)), httpMs: distribution(media.map(item => item.milliseconds)) })
  reporter.save()
}
module.exports = { run }
