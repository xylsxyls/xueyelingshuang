'use strict'

// Isolated TTS command substitute. No production hook or speech-quality claim.
const fs = require('node:fs')
const path = require('node:path')
const args = Object.fromEntries(process.argv.slice(2).map(value => {
  const split = value.indexOf('=')
  if (split < 1) throw new Error('Use --audio= --control= --text-file=')
  return [value.slice(0, split), value.slice(split + 1)]
}))
const audio = args['--audio']
const control = args['--control']
if (!audio || !control || !args['--text-file']) throw new Error('Missing isolated fixture paths')
const text = fs.readFileSync(args['--text-file'], 'utf8').replace(/^\uFEFF/, '').trim()
fs.writeFileSync(path.join(control, `${process.pid}.started.json`), JSON.stringify({ pid: process.pid, parentPid: process.ppid, text, audio }))
const began = Date.now()
const timer = setInterval(() => {
  if (!fs.existsSync(path.join(control, 'release'))) {
    if (Date.now() - began > 30000) { clearInterval(timer); process.exitCode = 2 }
    return
  }
  clearInterval(timer)
  const samples = 16000
  const wave = Buffer.alloc(44 + samples * 2)
  wave.write('RIFF', 0); wave.writeUInt32LE(wave.length - 8, 4); wave.write('WAVEfmt ', 8)
  wave.writeUInt32LE(16, 16); wave.writeUInt16LE(1, 20); wave.writeUInt16LE(1, 22)
  wave.writeUInt32LE(16000, 24); wave.writeUInt32LE(32000, 28)
  wave.writeUInt16LE(2, 32); wave.writeUInt16LE(16, 34); wave.write('data', 36)
  wave.writeUInt32LE(samples * 2, 40)
  for (let i = 0; i < samples; i++) wave.writeInt16LE(Math.round(4000 * Math.sin(2 * Math.PI * 440 * i / 16000)), 44 + i * 2)
  fs.writeFileSync(audio, wave)
}, 20)