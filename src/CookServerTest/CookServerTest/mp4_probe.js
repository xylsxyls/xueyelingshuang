'use strict'
const fs = require('node:fs')
const assert = require('node:assert/strict')
const crypto = require('node:crypto')

// Independent container inspection. Does not use the code under test or an
// assumed filename to decide codec, duration, frame rate or random access.
function inspectMp4(file) {
  const data = fs.readFileSync(file)
  const boxes = (start, end) => {
    const result = []
    for (let at = start; at + 8 <= end;) {
      let size = data.readUInt32BE(at), header = 8
      if (size === 1) { size = Number(data.readBigUInt64BE(at + 8)); header = 16 }
      else if (size === 0) size = end - at
      assert.ok(Number.isSafeInteger(size) && size >= header && at + size <= end, 'Invalid MP4 box size')
      result.push({ type: data.toString('ascii', at + 4, at + 8), at, start: at + header, end: at + size })
      at += size
    }
    return result
  }
  const children = box => boxes(box.start, box.end)
  const child = (box, type) => { const found = children(box).find(value => value.type === type); assert.ok(found, 'Missing ' + type); return found }
  const top = boxes(0, data.length), movie = top.find(value => value.type === 'moov'), media = top.find(value => value.type === 'mdat')
  assert.ok(movie && media)
  const tracks = children(movie).filter(box => box.type === 'trak').map(track => {
    const mdia = child(track, 'mdia'), mdhd = child(mdia, 'mdhd'), hdlr = child(mdia, 'hdlr')
    const version = data[mdhd.start], offset = mdhd.start + (version === 1 ? 20 : 12)
    const scale = data.readUInt32BE(offset), ticks = version === 1 ? Number(data.readBigUInt64BE(offset + 4)) : data.readUInt32BE(offset + 4)
    const table = child(child(mdia, 'minf'), 'stbl'), types = children(table), stsd = child(table, 'stsd')
    const sample = boxes(stsd.start + 8, stsd.end)[0], type = data.toString('ascii', hdlr.start + 8, hdlr.start + 12)
    const stts = child(table, 'stts'), stsz = child(table, 'stsz')
    const times = [], samples = data.readUInt32BE(stsz.start + 8)
    let timestamp = 0
    for (let i = 0; i < data.readUInt32BE(stts.start + 4); i++) {
      const count = data.readUInt32BE(stts.start + 8 + i * 8), delta = data.readUInt32BE(stts.start + 12 + i * 8)
      assert.ok(times.length + count <= 1000000)
      for (let n = 0; n < count; n++) { times.push(timestamp / scale); timestamp += delta }
    }
    let sampleBytes = 0
    const fixed = data.readUInt32BE(stsz.start + 4)
    if (fixed) sampleBytes = fixed * samples
    else for (let i = 0; i < samples; i++) sampleBytes += data.readUInt32BE(stsz.start + 12 + i * 4)
    const stss = types.find(box => box.type === 'stss'), keys = []
    if (stss) for (let i = 0; i < data.readUInt32BE(stss.start + 4); i++) keys.push(times[data.readUInt32BE(stss.start + 8 + i * 4) - 1])
    else keys.push(...times)
    let maxKeyframeGap = 0
    for (let i = 1; i < keys.length; i++) maxKeyframeGap = Math.max(maxKeyframeGap, keys[i] - keys[i - 1])
    return { type, codec: sample.type, seconds: ticks / scale, samples, fps: type === 'vide' ? samples * scale / ticks : undefined,
      width: type === 'vide' ? data.readUInt16BE(sample.start + 24) : undefined,
      height: type === 'vide' ? data.readUInt16BE(sample.start + 26) : undefined,
      sampleSizeHash: crypto.createHash('sha256').update(data.subarray(stsz.start, stsz.end)).digest('hex'),
      kbps: sampleBytes * 8 / (ticks / scale) / 1000, maxKeyframeGap }
  })
  return { bytes: data.length, fastStart: movie.at < media.at, tracks }
}

if (require.main === module) console.log(JSON.stringify(inspectMp4(process.argv[2]), null, 2))
function stripAudio(file, destination) {
  const data = fs.readFileSync(file)
  // Keep box sizes and chunk offsets unchanged; mark the entire audio track
  // as an opaque free box, leaving a real video-only input for the remux case.
  const walk = (start, end, action) => {
    for (let at = start; at + 8 <= end;) {
      const size = data.readUInt32BE(at), type = data.toString('ascii', at + 4, at + 8)
      assert.ok(size >= 8 && at + size <= end)
      action(at, at + size, type); at += size
    }
  }
  let changed = 0
  walk(0, data.length, (at, end, type) => {
    if (type !== 'moov') return
    walk(at + 8, end, (track, trackEnd, name) => {
      if (name !== 'trak') return
      walk(track + 8, trackEnd, (mdia, mdiaEnd, name) => {
        if (name !== 'mdia') return
        walk(mdia + 8, mdiaEnd, (header, headerEnd, name) => {
          if (name === 'hdlr' && data.toString('ascii', header + 16, header + 20) === 'soun') {
            data.write('free', track + 4, 4, 'ascii'); changed++
          }
        })
      })
    })
  })
  assert.equal(changed, 1); assert.notEqual(file, destination); fs.writeFileSync(destination, data)
}
module.exports = { inspectMp4, stripAudio }