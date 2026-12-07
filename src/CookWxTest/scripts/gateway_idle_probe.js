'use strict'
const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const assert = require('node:assert/strict')
const { performance } = require('node:perf_hooks')
const loadAccountForTest = require('../../NetGatewayTest/NetGatewayTest/read_wasm').loadAccountForTest
const { NetInterfaceRuntime } = require('../lib/wasmProject').load('network/NetInterfaceRuntime')
const { CookGatewayClient } = require('../lib/wasmProject').load('utils/cookGatewayClient')
const { TcpSocketHost } = require('../../NetGatewayTest/NetGatewayTest/service_gateway_process_test')

// Read-only remote diagnostic: no login, account mutation, upload or playback.
// Native-host timing is not evidence of WeChat background timer behavior.
async function main() {
  const options = Object.fromEntries(process.argv.slice(2).map(value => { const at = value.indexOf('='); assert.ok(at > 0); return [value.slice(0, at), value.slice(at + 1)] }))
  assert.deepEqual(Object.keys(options).sort(), ['--host', '--output', '--port', '--seconds'])
  const seconds = Number(options['--seconds']), port = Number(options['--port'])
  assert.ok(Number.isInteger(seconds) && seconds >= 65 && seconds <= 600 && Number.isInteger(port) && port > 0 && port <= 65535)
  const output = path.resolve(options['--output']); assert.ok(!fs.existsSync(output)); fs.mkdirSync(output, { recursive: true })
  const factory = path.resolve(__dirname, '../../../include/NetInterface/NetInterfaceAPI.js')
  const runtime = await NetInterfaceRuntime.load(require(factory), { randomSource: async size => Uint8Array.from(crypto.randomBytes(size)),
    moduleOptions: { noInitialRun: true, wasmBinary: require('../../NetGatewayTest/NetGatewayTest/read_wasm').readWasm(factory) } })
  const accountRuntime = await loadAccountForTest(runtime)
  const report = { boundary: 'Anonymous native TCP host; not WeChat or an authenticated user session', events: [], samples: [] }
  const client = new CookGatewayClient({ runtime, accountRuntime, product: 100, clock: () => performance.now(),
    onDiagnostic: (name, detail) => report.events.push({ at: Date.now(), name, detail }),
    transport: { protocol: 3, address: options['--host'], port, platform: 3,
      deviceId: Uint8Array.from(crypto.randomBytes(16)), createSocket: () => new TcpSocketHost(), clock: () => performance.now() } })
  const save = () => fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify(report, null, 2))
  try {
    await client.ensureConnected()
    const health = await client.request({ url: '/api/health', timeout: 10000 })
    report.healthStatus = health.statusCode
    const began = performance.now()
    while (performance.now() - began < seconds * 1000) {
      const service = client.network, current = service && service.current
      report.samples.push({ elapsed: performance.now() - began, serviceGeneration: service && service.generation,
        ready: !!(service && service.ready), ping: current && current.lastPing, pong: current && current.lastPong,
        outstanding: current && current.pingOutstanding })
      save()
      await new Promise(resolve => setTimeout(resolve, 5000))
    }
    report.completed = true
  } finally { save(); client.dispose() }
  console.log(JSON.stringify({ completed: report.completed, healthStatus: report.healthStatus, samples: report.samples.length, events: report.events.length }))
}
main().catch(error => { console.error(error.stack); process.exitCode = 1 })