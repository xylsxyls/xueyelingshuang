'use strict'
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const net = require('node:net')
const crypto = require('node:crypto')

// Production negative contract only. This does not install a test authority.
async function run({ check, request, tickets, ticket, resources, binary, port, data, uri }) {
  const unavailable = result => {
    assert.equal(result.status, 503)
    assert.equal(result.bytes.length, 0)
    assert.equal(result.headers['cache-control'], 'no-store')
    assert.equal(result.headers.etag, undefined)
  }
  await check('740 production ready declares authority unavailable', async () => {
    assert.deepEqual(fs.readFileSync(path.join(tickets, 'ready')), Buffer.from([1, 0]))
  })
  await check('741 GET HEAD and Range return no media without current authority', async () => {
    unavailable(await request())
    unavailable(await request({}, 'HEAD'))
    unavailable(await request({ Range: 'bytes=0-31' }))
  })
  await check('742 conditions and repeated requests cannot bypass current authority', async () => {
    for (const headers of [{ 'If-None-Match': '*' }, { 'If-None-Match': '"123_456_789-' + data.length + '"' },
      { Range: 'bytes=0-31', 'If-Range': '"123_456_789-' + data.length + '"' },
      { Range: 'bytes=18446744073709551616-' }, {}]) unavailable(await request(headers))
  })
  await check('743 audio also requires current authority and enforces descriptor type', async () => {
    for (const [suffix, type] of [['wav', 'audio/wav'], ['mp3', 'audio/mpeg']]) {
      const token = crypto.randomBytes(32).toString('hex')
      const file = path.join(resources, 'voice.' + suffix)
      fs.writeFileSync(file, data.subarray(0, 32044))
      ticket(token, { path: file, type, version: 'female_0123abcdef.' + suffix })
      unavailable(await request({}, 'GET', '/audio/' + token + '.' + suffix))
      unavailable(await request({ Range: 'bytes=0-7' }, 'HEAD', '/audio/' + token + '.' + suffix))
      assert.equal((await request({}, 'GET', '/video/' + token + '.mp4')).status, 404)
    }
  })
  await check('744 invalid paths methods and expired tickets remain rejected', async () => {
    for (const target of ['/api/account', '/video/../CookServer.ini', '/video/' + 'f'.repeat(64) + '.mp4'])
      assert.equal((await request({}, 'GET', target)).status, 404)
    assert.equal((await request({}, 'POST')).status, 405)
    const expired = 'a'.repeat(64), outside = 'b'.repeat(64)
    ticket(expired, { expires: '1' }); ticket(outside, { path: binary })
    assert.equal((await request({}, 'GET', '/video/' + expired + '.mp4')).status, 403)
    assert.equal((await request({}, 'GET', '/video/' + outside + '.mp4')).status, 404)
  })
  await check('746 concurrent and fragmented requests keep the listener responsive', async () => {
    await Promise.all(Array.from({ length: 16 }, async () => unavailable(await request({ Range: 'bytes=1-7' }))))
    const received = await new Promise((resolve, reject) => {
      const socket = net.connect(port, '127.0.0.1')
      const chunks = []
      socket.on('data', bytes => chunks.push(bytes))
      socket.once('error', reject)
      socket.setTimeout(5000, () => socket.destroy(new Error('fragmented HTTP request timed out')))
      socket.once('end', () => resolve(Buffer.concat(chunks)))
      socket.once('connect', () => {
        socket.write('GET ' + uri + ' HTTP/1.1\r\nHo')
        setTimeout(() => { if (!socket.destroyed) socket.write('st: localhost\r\nConnection: close\r\n\r\n') }, 20)
      })
    })
    assert.match(received.toString(), /^HTTP\/1\.1 503 /)
    assert.equal(received.subarray(received.indexOf('\r\n\r\n') + 4).length, 0)
    const stalled = net.connect(port, '127.0.0.1')
    const closed = new Promise((resolve, reject) => {
      const timer = setTimeout(() => { stalled.destroy(); reject(new Error('idle header was not reclaimed')) }, 5000)
      stalled.once('error', reject)
      stalled.once('close', () => { clearTimeout(timer); resolve() })
      stalled.once('connect', () => stalled.write('GET /video/'))
    })
    try { unavailable(await request()); await closed } finally { stalled.destroy() }
  })
}

module.exports = { run }