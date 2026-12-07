'use strict'
const assert = require('node:assert/strict')
const { performance } = require('node:perf_hooks')
const { until } = require('./wait')
const { CookConnectionRecovery } = require('../lib/wasmProject').load('utils/cookConnectionRecovery')

// The fixture's actual raw socket drops input without a close event. C++ owns
// heartbeat and time; do not inspect fields from the removed JS protocol.
function configure(options) {
  const fault = { blocked: false, dropped: 0, events: [] }
  options.onDiagnostic = (name, detail) => fault.events.push({ name, detail })
  return fault
}
async function run(client, fault, reporter) {
  const owner = client.snapshot().userId, controller = client.network
  const recovery = new CookConnectionRecovery(client)
  const before = performance.now()
  try {
    fault.blocked = true
    controller.schedulePump()
    await until(() => !client.snapshot().connected && client.snapshot().recovering, 'silent raw TCP input revokes online state through C++ heartbeat', 100000)
    assert.ok(fault.dropped > 0, 'The actual socket host did not drop incoming TCP bytes')
    assert.ok(fault.events.some(event => event.name === 'IDENTITY_RECHECK'))
    // Wait past the framework's real 30-second recovery window. No page or
    // business request is allowed to trigger the eventual successful restore.
    await until(() => controller.disposed, 'bounded inner recovery window exhausted', 40000)
    assert.equal(client.hasIdentity, true)
    fault.blocked = false
    await until(() => client.snapshot().connected && client.snapshot().userId === owner, 'idle outer recovery restores Account proof', 40000)
    assert.notEqual(client.network, controller)
    assert.equal(client.snapshot().userCategory, 'normal')
    assert.equal(client.snapshot().vipLevel, 0)
    const result = await client.request({ url: '/api/account' })
    assert.equal(result.data.account.userId, owner)
    reporter.report.cases.push({ name: 'Silent PONG loss disconnects; after >30s outage idle page automatically restores TLS and authoritative same-user VIP0 without login or business replay',
      pass: true, milliseconds: performance.now() - before, events: fault.events })
    reporter.save()
  } finally { fault.blocked = false; recovery.stop() }
}
module.exports = { configure, run }