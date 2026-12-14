'use strict'
const assert = require('node:assert/strict')
const http = require('node:http')
const fs = require('node:fs')
const path = require('node:path')
const { createHash } = require('node:crypto')
const { performance } = require('node:perf_hooks')

// Real native-playback URL issued over the gateway; HTTP bytes never enter Wasm.
async function checkGatewayHttpVideo(client, report, resourceRoot) {
  const began = performance.now()
  let first
  do {
    first = await client.request({ url: '/api/videos/playback', data: { videoId: 'cook_000001' } })
    assert.equal(first.statusCode, 200); assert.equal(first.data.ok, true)
    if (first.data.ready !== false) break
    assert.ok(['queued', 'processing', 'busy'].includes(first.data.processingState), JSON.stringify(first.data))
    assert.ok(!first.data.url, 'Pending output must not expose a partial HTTP file')
    assert.ok(performance.now() - began < 1200000, 'Background video encoding timed out')
    await new Promise(resolve => setTimeout(resolve, 3000))
  } while (true)
  assert.equal(first.statusCode, 200); assert.equal(first.data.ok, true)
  const source = first.data.url
  assert.match(first.data.version, /^[0-9a-f]{64}$/)
  const artifact = path.join(resourceRoot, 'data/video-playback', first.data.version + '.mp4')
  const response = await new Promise((resolve, reject) => {
    http.get(source, { agent: false }, resolve).once('error', reject)
  })
  assert.equal(response.statusCode, 200)
  const received = createHash('sha256')
  let receivedBytes = 0
  for await (const chunk of response) {
    received.update(chunk)
    receivedBytes += chunk.length
  }
  const expected = createHash('sha256')
  for await (const chunk of fs.createReadStream(artifact)) expected.update(chunk)
  assert.equal(receivedBytes, fs.statSync(artifact).size)
  assert.equal(received.digest('hex'), expected.digest('hex'))
  const status = await client.request({ url: '/api/videos/processing', data: { videoId: 'cook_000001' } })
  assert.equal(status.statusCode, 200); assert.equal(status.data.ready, true); assert.ok(!status.data.url)
  report.cases.push({ name: 'Background video prepared before HTTP capability issuance', pass: true,
    milliseconds: performance.now() - began, sourceBytes: first.data.sourceBytes, playbackBytes: first.data.playbackBytes })
  const again = await client.request({ url: '/api/videos/playback', data: { videoId: 'cook_000001' } })
  assert.equal(again.data.url, source)
  const refreshed = await client.request({ url: '/api/videos/playback', data: { videoId: 'cook_000001', refresh: 1 } })
  assert.equal(refreshed.statusCode, 200); assert.notEqual(refreshed.data.url, source)
  assert.ok(refreshed.data.expiresInSeconds > 0 && refreshed.data.expiresInSeconds <= 7200)
  for (const url of [source, refreshed.data.url]) {
    const status = await new Promise((resolve, reject) => {
      const request = http.request(url, { method: 'HEAD', agent: false }, response => {
        response.resume(); response.once('end', () => resolve(response.statusCode))
      }); request.once('error', reject); request.end()
    })
    assert.equal(status, 200, 'Refreshing must preserve an unexpired prior lease')
  }
  report.cases.push({ name: 'Explicit refresh issues a new bounded address; both original and refreshed records remain usable until their own deadline', pass: true })
  const get = range => new Promise((resolve, reject) => {
    const began = performance.now()
    http.get(source, { headers: { Range: range }, agent: false }, response => {
      let bytes = 0, firstByte
      response.on('data', data => { if (firstByte === undefined) firstByte = performance.now() - began; bytes += data.length })
      response.on('error', reject)
      response.on('end', () => resolve({ status: response.statusCode, bytes, firstByte, milliseconds: performance.now() - began }))
    }).on('error', reject)
  })
  const responses = []
  for (let batch = 0; batch < 4; batch++) {
    const downloads = Array.from({ length: 8 }, (_, i) => {
      const start = (batch * 8 + i) * 65536
      return get('bytes=' + start + '-' + (start + 524287)).then(result => {
        assert.equal(result.status, 206); assert.equal(result.bytes, 524288); responses.push(result)
      })
    })
    // These are the same independent calls made on the My page while images load.
    await Promise.all(downloads.concat(['/api/account', '/api/recipes?scope=catalog',
      '/api/users/feed?mode=liked', '/api/users/feed?mode=favorite', '/api/users/feed?mode=created'].map(async url => {
      const response = await client.request({ url })
      assert.equal(response.statusCode, 200, url + ' failed during video HTTP traffic')
      assert.equal(client.snapshot().connected, true)
      assert.equal(client.snapshot().userCategory, 'normal')
    })))
  }
  report.cases.push({ name: 'HTTP video seeking under 8-reader load concurrent with My-page gateway requests retains verified identity',
    pass: true, samples: responses, totalBytes: responses.reduce((sum, item) => sum + item.bytes, 0) })
  const clip = async (index, version = '') => {
    const result = await client.request({ url: '/api/videos/playback', data: { videoId: 'cook_000001',
      mode: 'segments', initialSeconds: 3, nextSeconds: 5, segmentIndex: index, version } })
    assert.equal(result.statusCode, 200)
    assert.equal(result.data.segmentIndex, index)
    return result.data
  }
  const firstClip = await clip(0)
  const [secondClip, previousClip] = await Promise.all([clip(1, firstClip.version), clip(0, firstClip.version)])
  assert.equal(firstClip.startMilliseconds, 0)
  assert.equal(firstClip.endMilliseconds, 3000)
  assert.equal(secondClip.startMilliseconds, 3000)
  assert.equal(secondClip.endMilliseconds, 8000)
  assert.equal(secondClip.version, firstClip.version)
  assert.equal(previousClip.cacheKey, firstClip.cacheKey)
  assert.notEqual(secondClip.cacheKey, firstClip.cacheKey)
  for (const item of [firstClip, secondClip]) {
    assert.ok(item.actualStartMilliseconds <= item.startMilliseconds)
    await new Promise((resolve, reject) => {
      const request = http.get(item.url, { headers: { Range: 'bytes=0-15' }, agent: false }, response => {
        const bytes = []
        response.on('data', chunk => bytes.push(chunk))
        response.once('error', reject)
        response.once('end', () => {
          try {
            assert.equal(response.statusCode, 206)
            assert.equal(Buffer.concat(bytes).subarray(4, 8).toString('ascii'), 'ftyp')
            resolve()
          } catch (error) { reject(error) }
        })
      })
      request.setTimeout(10000, () => request.destroy(new Error('Timed out reading the HTTP clip')))
      request.once('error', reject)
    })
  }
  report.cases.push({ name: 'Actual 3s and 5s HTTP MP4 clips share one media version; revisiting the first retains its cache key', pass: true })
}
module.exports = { checkGatewayHttpVideo }
