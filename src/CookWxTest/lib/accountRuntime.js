'use strict'
const path = require('node:path')
const project = require('./wasmProject')

// Exercise the application's real cross-heap/Sender composition, not the
// gateway test host's independent Account-only adapter.
async function loadAccountForTest(runtime) {
  const entry = path.join(project.root(), 'cache/AccountAPI.js')
  if (!runtime.cookWire) {
    runtime.cookWire = await project.load('cache/CookWire')({ wasmBinary: project.read('cache/CookWire.wasm') })
    runtime.cookWire.wasmBits = require(entry).sdk.bits
  }
  return project.load('network/AccountRuntime').loadAccountRuntime(require(entry), runtime,
    { wasmBinary: project.readWasm(entry) })
}
module.exports = { loadAccountForTest }
