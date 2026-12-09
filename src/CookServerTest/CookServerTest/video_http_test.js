'use strict'

// Integration of the published child entry and real sockets. Isolated files only.
const fs = require('node:fs')
const path = require('node:path')
const http = require('node:http')
const net = require('node:net')
const crypto = require('node:crypto')
const assert = require('node:assert/strict')
const { spawn } = require('node:child_process')

async function main() {
  assert.ok(process.argv.length <= 3, 'Use [CookHttpServer executable]; records are isolated lease fixtures, not Account integration')
  const authorizationUnavailable = false
  const input = path.resolve(process.argv[2] || 'common/CookServer/CookHttpServer1.1.exe')
  const inputName = path.basename(input)
  const binary = inputName.startsWith('CookServer') ? path.join(path.dirname(input), 'CookHttpServer' + inputName.slice(10)) : input
  assert.match(path.basename(binary), /^CookHttpServer(?:[\d.]+|d)\.exe$/, 'Test the independently linked media executable')
  const root = path.resolve(__dirname, '../../temp/CookWxTest/video-http-' + Date.now() + '-' + process.pid)
  const bin = path.join(root, '程序 空间'), resources = path.join(root, '资源 空间'), tickets = path.join(resources, crypto.randomBytes(32).toString('hex'))
  fs.mkdirSync(bin, { recursive: true }); fs.mkdirSync(tickets, { recursive: true })
  // A media-only deployment must start without either database runtime DLL.
  fs.copyFileSync(binary, path.join(bin, path.basename(binary)))
  const socket = net.createServer()
  await new Promise(resolve => socket.listen(0, '127.0.0.1', resolve))
  const port = socket.address().port
  await new Promise(resolve => socket.close(resolve))
  fs.writeFileSync(path.join(bin, 'CookServer.ini'), '[VideoHttp]\nListenHost=127.0.0.1\nPort=' + port + '\nIdleMilliseconds=1500\n')
  const data = crypto.randomBytes(16 * 1024 * 1024 + 127)
  const media = path.join(resources, '视频 test.mp4')
  fs.writeFileSync(media, data)
  const token = crypto.randomBytes(32).toString('hex')
  const ticket = (name, values = {}) => {
    const issued = Math.floor(Date.now() / 1000)
    const file = values.path || media
    const stat = fs.statSync(file, { bigint: true })
    const grant = { product: 100, uid: 'lease-fixture', generation: '1'.repeat(32), verified: String(issued),
      sessionExpires: String(issued + 600), requiredVip: 0 }
    const canonical = path.resolve(file).replace(/\\/g, '/')
    fs.writeFileSync(path.join(tickets, name + '.json'), JSON.stringify({
      schema: 2, capability: name, issuer: path.basename(tickets), resource: 'fixture-video',
      expires: String(issued + 600), issued: String(issued), lifetime: 600, grant: JSON.stringify(grant),
      bytes: String(stat.size), stamp: String(process.platform === 'win32' ? stat.mtimeNs / 100n + 116444736000000000n : stat.mtimeNs),
      version: '123_456_789', ...values,
      path: process.platform === 'win32' ? canonical.toLowerCase() : canonical
    }))
  }
  ticket(token)
  const uri = '/video/' + token + '.mp4'
  const child = spawn(path.join(bin, path.basename(binary)), ['--video-http-child', tickets, String(process.pid), resources], { windowsHide: true })
  let output = '', count = 0, spawnError
  child.once('error', error => { spawnError = error })
  child.stdout.on('data', x => { output += x }); child.stderr.on('data', x => { output += x })
  const report = { cases: [], binary, root, state: 'running',
    scope: 'Production HTTP listener and real finite lease validator with controlled local records; Account issuance tested separately through gateway_v3_smoke',
    accountIntegration: 'NOT_RUN in this local protocol fixture', mediaPlayback: 'NOT_RUN: HTTP bytes are not rendered playback' }
  const check = async (name, work) => { await work(); count++; report.cases.push(name); console.log('PASS ' + name) }
  const request = (headers = {}, method = 'GET', target = uri) => new Promise((resolve, reject) => {
    const pending = http.request({ host: '127.0.0.1', port, path: target, method, headers, agent: false }, result => {
      const chunks = []
      result.on('data', bytes => chunks.push(bytes))
      result.on('error', reject)
      result.on('end', () => resolve({ status: result.statusCode, headers: result.headers, bytes: Buffer.concat(chunks) }))
    })
    pending.setTimeout(10000, () => pending.destroy(new Error('HTTP test timeout')))
    pending.on('error', reject); pending.end()
  })
  try {
    await check('independent CookHttpServer rejects startup without its parent channel', async () => {
      const invalid = spawn(path.join(bin, path.basename(binary)), [], { windowsHide: true })
      let error = ''
      invalid.stderr.on('data', bytes => { error += bytes })
      await new Promise((resolve, reject) => {
        const timer = setTimeout(() => { invalid.kill(); reject(new Error('Missing-parent entry did not exit')) }, 5000)
        invalid.once('error', reject)
        invalid.once('exit', code => { clearTimeout(timer); code === 1 ? resolve() : reject(new Error('Unexpected entry result ' + code)) })
      })
      assert.match(error, /must be started by CookServer/)
    })
    const deadline = Date.now() + 10000
    while (!fs.existsSync(path.join(tickets, 'ready'))) {
      if (spawnError || child.exitCode !== null || Date.now() > deadline)
        throw new Error('child startup failed: ' + (spawnError ? spawnError.message : child.exitCode) + ' ' + output)
      await new Promise(resolve => setTimeout(resolve, 20))
    }
    await check('voice control startup failure is distinct from an HTTP listen failure', async () => {
      const invalidChannel = path.join(resources, 'invalid-test-channel')
      fs.mkdirSync(invalidChannel)
      const result = require('node:child_process').spawnSync(path.join(bin, path.basename(binary)),
        ['--video-http-child', invalidChannel, String(process.pid), resources], { windowsHide: true, timeout: 10000 })
      assert.equal(result.status, 1, result.error)
      assert.match(fs.readFileSync(path.join(invalidChannel, 'startup-error'), 'utf8'), /voice control/)
      assert.equal(fs.existsSync(path.join(invalidChannel, 'ready')), false)
    })
    await check('745 second media process fails cleanly when the listen port is occupied', async () => {
      const otherTickets = path.join(resources, crypto.randomBytes(32).toString('hex'))
      fs.mkdirSync(otherTickets)
      const other = spawn(path.join(bin, path.basename(binary)),
        ['--video-http-child', otherTickets, String(process.pid), resources], { windowsHide: true })
      other.stdout.resume(); other.stderr.resume()
      await new Promise((resolve, reject) => {
        const timer = setTimeout(() => { other.kill(); reject(new Error('Occupied-port startup did not stop')) }, 10000)
        other.once('error', error => { clearTimeout(timer); reject(error) })
        other.once('exit', code => { clearTimeout(timer); code === 1 ? resolve() : reject(new Error('Occupied-port exit ' + code)) })
      })
      assert.equal(fs.existsSync(path.join(otherTickets, 'ready')), false)
      const reason = fs.readFileSync(path.join(otherTickets, 'startup-error'), 'utf8')
      assert.ok(reason.includes('listen 127.0.0.1:' + port), reason)
      assert.match(reason, /EADDRINUSE \(-?\d+\)/)
      const result = await request({ Range: 'bytes=0-31' })
      assert.equal(result.status, authorizationUnavailable ? 503 : 206)
      assert.deepEqual(result.bytes, authorizationUnavailable ? Buffer.alloc(0) : data.subarray(0, 32))
    })
    if (authorizationUnavailable) {
      await require('./video_http_unavailable_cases').run({ check, request, tickets, ticket, resources, binary, port, data, uri })
    } else {
    await check('HEAD length/type/no body', async () => {
      const result = await request({}, 'HEAD')
      assert.equal(result.status, 200); assert.equal(Number(result.headers['content-length']), data.length)
      assert.equal(result.bytes.length, 0); assert.equal(result.headers['accept-ranges'], 'bytes')
    })
    await check('full GET streams exact file without segmentation', async () => {
      const result = await request(); assert.equal(result.status, 200); assert.deepEqual(result.bytes, data)
    })
    await check('972 first-body block boundaries preserve exact GET, HEAD and conditional responses', async () => {
      for (const size of [1, 32767, 32768, 32769, 65536, 65537]) {
        const result = await request({ Range: 'bytes=0-' + (size - 1) })
        assert.equal(result.status, 206)
        assert.equal(Number(result.headers['content-length']), size)
        assert.deepEqual(result.bytes, data.subarray(0, size))
        const head = await request({}, 'HEAD')
        assert.equal(head.bytes.length, 0)
        const unchanged = await request({ 'If-None-Match': result.headers.etag })
        assert.equal(unchanged.status, 304)
        assert.equal(unchanged.bytes.length, 0)
      }
    })
    await check('bounded/middle/open/suffix ranges and clamped end', async () => {
      for (const [range, start, end] of [['bytes=0-0', 0, 0], ['bytes=40000-180000', 40000, 180000],
        ['bytes=16000000-', 16000000, data.length - 1], ['bytes=-257', data.length - 257, data.length - 1],
        ['bytes=16777000-99999999', 16777000, data.length - 1]]) {
        const result = await request({ Range: range }); assert.equal(result.status, 206)
        assert.equal(result.headers['content-range'], 'bytes ' + start + '-' + end + '/' + data.length)
        assert.deepEqual(result.bytes, data.subarray(start, end + 1))
      }
    })
    await check('malformed/multiple/overflow/out-of-bounds ranges', async () => {
      for (const range of ['bytes=99-2', 'bytes=-0', 'bytes=0-1,4-5', 'bytes=18446744073709551616-', 'bytes=999999999-', 'wat=0-1']) {
        const result = await request({ Range: range }); assert.equal(result.status, 416)
        assert.equal(result.headers['content-range'], 'bytes */' + data.length)
      }
    })
    await check('ETag and If-Range preserve entity semantics', async () => {
      const head = await request({}, 'HEAD')
      assert.equal((await request({ 'If-None-Match': head.headers.etag })).status, 304)
      assert.equal((await request({ Range: 'bytes=1-8', 'If-Range': head.headers.etag })).status, 206)
      const full = await request({ Range: 'bytes=1-8', 'If-Range': '"old"' })
      assert.equal(full.status, 200); assert.deepEqual(full.bytes, data)
    })
    await check('unknown/expired/traversal/outside-root/unsupported methods rejected', async () => {
      assert.equal((await request({}, 'GET', '/api/account')).status, 404)
      assert.equal((await request({}, 'GET', '/video/../CookServer.ini')).status, 404)
      assert.equal((await request({}, 'POST')).status, 405)
      const expired = 'a'.repeat(64), outside = 'b'.repeat(64)
      ticket(expired, { expires: '1' }); ticket(outside, { path: binary })
      assert.equal((await request({}, 'GET', '/video/' + expired + '.mp4')).status, 403)
      assert.equal((await request({}, 'GET', '/video/' + outside + '.mp4')).status, 404)
    })
    await check('lease identity/product/generation/issuer/file/expiry bindings reject before HEAD or 304', async () => {
      const issued = Math.floor(Date.now() / 1000)
      const validGrant = { product: 100, uid: 'fixture', generation: '2'.repeat(32), verified: String(issued),
        sessionExpires: String(issued + 600), requiredVip: 0 }
      const bad = [ { schema: 1 }, { issuer: '0'.repeat(64) }, { capability: 'f'.repeat(64) },
        { bytes: '1' }, { stamp: '0' }, { resource: '' },
        ...[{ product: 101 }, { uid: '' }, { generation: 'x' }, { verified: '0' },
          { sessionExpires: String(issued - 1) }, { sessionExpires: String(issued + 1) },
          { requiredVip: undefined }, { requiredVip: null },
          { requiredVip: 1, vipLevel: 0 }, { requiredVip: 1, vipLevel: 1, vipUntil: String(issued - 1) }]
          .map(change => ({ grant: JSON.stringify({ ...validGrant, ...change }) })) ]
      for (const change of bad) {
        const name = crypto.randomBytes(32).toString('hex')
        ticket(name, change)
        for (const method of ['GET', 'HEAD']) {
          const rejected = await request({ 'If-None-Match': '*', Range: 'bytes=0-31' }, method, '/video/' + name + '.mp4')
          assert.equal(rejected.status, 403, JSON.stringify(change)); assert.equal(rejected.bytes.length, 0)
        }
      }
      const expires = crypto.randomBytes(32).toString('hex')
      ticket(expires, { expires: String(issued + 1) })
      await new Promise(resolve => setTimeout(resolve, 1200))
      assert.equal((await request({ 'If-None-Match': '*' }, 'GET', '/video/' + expires + '.mp4')).status, 403)
    })
    await check('repeated random seeks under 16-client load remain exact', async () => {
      for (let batch = 0; batch < 10; batch++) await Promise.all(Array.from({ length: 16 }, async (_, index) => {
        const start = (batch * 123457 + index * 312567) % (data.length - 100000)
        const result = await request({ Range: 'bytes=' + start + '-' + (start + 99999) })
        assert.equal(result.status, 206); assert.deepEqual(result.bytes, data.subarray(start, start + 100000))
      }))
    })
    await check('aborted and stalled clients do not block healthy readers', async () => {
      await Promise.all(Array.from({ length: 16 }, () => new Promise(resolve => {
        const pending = http.get({ host: '127.0.0.1', port, path: uri, agent: false }, result => {
          result.once('data', () => { pending.destroy(); resolve() })
        }); pending.on('error', resolve)
      })))
      const stalled = net.connect(port, '127.0.0.1')
      stalled.on('error', () => {}); stalled.write('GET /video/')
      const closed = new Promise(resolve => stalled.once('close', resolve))
      assert.equal((await request({ Range: 'bytes=0-9' })).bytes.length, 10)
      await Promise.race([closed, new Promise((_, reject) => setTimeout(() => { stalled.destroy(); reject(new Error('idle header was not reclaimed')) }, 4000))])
    })
    await check('audio type, complete bytes, Range and capability type isolation', async () => {
      const audioToken = crypto.randomBytes(32).toString('hex')
      const audioBytes = data.subarray(0, 32044)
      const audioPath = path.join(resources, 'voice.wav')
      fs.writeFileSync(audioPath, audioBytes)
      ticket(audioToken, { path: audioPath, type: 'audio/wav', version: 'female_0123abcdef.wav' })
      const target = '/audio/' + audioToken + '.wav'
      const whole = await request({}, 'GET', target)
      assert.equal(whole.status, 200); assert.equal(whole.headers['content-type'], 'audio/wav')
      assert.deepEqual(whole.bytes, audioBytes)
      const middle = await request({ Range: 'bytes=100-199' }, 'GET', target)
      assert.equal(middle.status, 206); assert.deepEqual(middle.bytes, audioBytes.subarray(100, 200))
      assert.equal((await request({}, 'GET', '/video/' + audioToken + '.mp4')).status, 404)
      assert.equal((await request({}, 'GET', '/audio/' + audioToken + '.mp3')).status, 404)
    })
    await check('fragmented request headers resume after receive backpressure', async () => {
      const received = await new Promise((resolve, reject) => {
        const socket = net.connect(port, '127.0.0.1')
        const chunks = []
        socket.on('data', bytes => chunks.push(bytes))
        socket.once('error', reject)
        socket.setTimeout(5000, () => socket.destroy(new Error('Fragmented request timeout')))
        socket.once('end', () => resolve(Buffer.concat(chunks)))
        socket.once('connect', () => {
          socket.write('GET ' + uri + ' HTTP/1.1\r\nHo')
          setTimeout(() => socket.write('st: localhost\r\nRange: bytes=4-10\r\nConnection: close\r\n\r\n'), 20)
        })
      })
      const split = received.indexOf('\r\n\r\n')
      assert.match(received.subarray(0, split).toString(), /^HTTP\/1\.1 206 /)
      assert.deepEqual(received.subarray(split + 4), data.subarray(4, 11))
    })
    }
    await check('747 owned stop file closes child and listener', async () => {
      fs.writeFileSync(path.join(tickets, 'stop'), '')
      await new Promise((resolve, reject) => {
        const timer = setTimeout(() => reject(new Error('child failed to stop')), 5000)
        child.once('exit', code => { clearTimeout(timer); code === 0 ? resolve() : reject(new Error('child exit ' + code)) })
      })
      await assert.rejects(request(), error => error.code === 'ECONNREFUSED')
    })
    await check('964 default HTTP logs live beside the executable and archive there after normal stop', async () => {
      const archive = path.join(bin, path.basename(binary, '.exe') + '_log')
      assert.ok(fs.existsSync(archive), 'Default archive must be beside the HTTP executable')
      const archived = fs.readdirSync(archive).flatMap(session => fs.readdirSync(path.join(archive, session))
        .filter(name => name.endsWith('.log')).map(name => path.join(archive, session, name)))
      assert.ok(archived.length > 0)
      assert.ok(archived.some(file => fs.readFileSync(file, 'utf8').includes('[    END]')))
      assert.ok(!fs.readdirSync(bin).some(name => name.startsWith(path.basename(binary, '.exe') + '_') && name.endsWith('.0.log')))
      assert.ok(!fs.existsSync(path.join(resources, 'data/logs')), 'Media resources must not receive process logs')
    })
    report.passed = count
    report.state = 'passed'
  } catch (error) {
    report.state = 'failed'
    report.error = String(error.stack || error)
    throw error
  } finally {
    try {
      if (!spawnError && child.exitCode === null && child.signalCode === null) {
        const exited = new Promise((resolve, reject) => {
          const timer = setTimeout(() => reject(new Error('owned HTTP child cleanup timed out')), 5000)
          child.once('exit', () => { clearTimeout(timer); resolve() })
        })
        child.kill()
        await exited
      }
    } catch (error) {
      report.state = 'failed'; report.cleanupError = String(error.stack || error)
    }
    report.output = output; fs.writeFileSync(path.join(root, 'report.json'), JSON.stringify(report, null, 2))
    if (report.cleanupError) throw new Error(report.cleanupError)
  }
  console.log(JSON.stringify({ passed: count, report: path.join(root, 'report.json') }))
}
main().catch(error => { console.error(error); process.exitCode = 1 })
