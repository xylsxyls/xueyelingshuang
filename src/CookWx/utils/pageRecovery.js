'use strict'
const config = require('./config')

// Restore only visible read models after a newly verified connection. Never
// resend a write or trust the old connection's account marker.
function watch(page, restore) {
  stop(page)
  if (config.NETWORK_TRANSPORT !== 'gateway') return
  const gateway = require('./cookGateway')
  let connected = gateway.snapshot().connected
  page._stopReadRecovery = gateway.subscribe(state => {
    const recovered = !connected && state.connected
    connected = state.connected
    if (recovered && page.pageActive) restore()
  })
}
function stop(page) {
  if (page._stopReadRecovery) page._stopReadRecovery()
  page._stopReadRecovery = null
}
module.exports = { watch, stop }