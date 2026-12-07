'use strict'

const fs = require('node:fs')
const { performance } = require('node:perf_hooks')
const { CookGatewayFileIo } = require('../lib/wasmProject').load('utils/cookGatewayFileIo')

// Observe the real receiver. No frame, filesystem result or clock is replaced.
function observe(client) {
  const started = performance.now()
  const events = []
  const record = (name, details) => events.push(Object.assign({ name, ms: performance.now() - started }, details))
  const ioCall = CookGatewayFileIo.prototype.call
  const flow = client.files.flow
  const open = client.files.open
  CookGatewayFileIo.prototype.call = function(name, options) {
    record('io.' + name, { position: options.position, length: options.length, bytes: options.data && options.data.byteLength })
    return ioCall.call(this, name, options).finally(() => record('io.done.' + name))
  }
  client.files.flow = function(job, ...args) {
    const pending = flow.call(this, job, ...args)
    if (job.flow) {
      const accept = job.flow.accept
      job.flow.accept = function(frame) {
        const result = accept.call(this, frame)
        if (result) record('frame', { kind: frame.kind, bytes: frame.payload.length })
        return result
      }
    }
    return pending
  }
  client.files.open = async function(...args) {
    record('open.begin')
    try { return await open.apply(this, args) } finally { record('open.end') }
  }
  return { save(file) {
    CookGatewayFileIo.prototype.call = ioCall
    client.files.flow = flow
    client.files.open = open
    fs.writeFileSync(file, JSON.stringify(events, null, 2))
  } }
}

module.exports = { observe }