'use strict'
const fs = require('node:fs')
const path = require('node:path')
const { execFileSync } = require('node:child_process')
let project

function root() {
  if (project) return project
  const repository = path.resolve(__dirname, '../../..')
  if (!process.env.COOK_WASM_SDK_ROOT || process.env.COOK_WASM_PROJECT) {
    project = path.resolve(process.env.COOK_WASM_PROJECT || path.join(repository, 'src/CookWx'))
    return project
  }
  const sdkRoot = process.env.COOK_WASM_SDK_ROOT || repository
  const module = require(path.join(sdkRoot, 'include/NetPeer/NetPeerAPI.js'))
  const temporary = path.join(repository, 'src/temp/CookWxTest')
  fs.mkdirSync(temporary, { recursive: true })
  // PIDs are reused; never replace an older worker's project or cache a failed assembly.
  const owned = fs.mkdtempSync(path.join(temporary, 'wasm-project-' + process.pid + '-'))
  const destination = path.join(owned, 'project')
  // Assemble once per test process. No generated files are written to src/CookWx.
  execFileSync(process.env.CLOUD_REBUILD_PYTHON || 'python', [path.join(repository, 'src/CookWxTest/scripts/assemble_project.py'),
    '--output', destination, '--configuration', module.sdk.configuration, '--bits', String(module.sdk.bits),
    '--sdk-root', sdkRoot], { windowsHide: true, stdio: 'pipe' })
  project = destination
  return project
}

function load(file) {
  if (file === 'network/NetInterfaceRuntime') return { NetInterfaceRuntime: { async load(factory, options) {
    const runtime = await require('../../NetGatewayTest/NetGatewayTest/NetInterfaceRuntime').NetPeerRuntime.load(factory, options)
    runtime.cookWire = await load('cache/CookWire')({ wasmBinary: read('cache/CookWire.wasm') })
    runtime.cookWire.wasmBits = factory.sdk.bits
    return runtime
  } } }
  if (file === 'network/NetInterfaceAPI') file = 'cache/NetPeerAPI'
  return require(path.join(root(), file))
}
function read(file) { return fs.readFileSync(path.join(root(), file)) }
function readSdk(name) {
  const sdk = load('cache/' + (name === 'NetInterface' ? 'NetPeer' : name) + 'API').sdk
  return read('cache/' + sdk.wasm)
}
module.exports = { root, load, read, readSdk }