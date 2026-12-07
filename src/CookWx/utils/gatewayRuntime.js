'use strict'

// Each local SDK may allocate a whole Wasm heap. Cache failed initialization
// too: a timed-out instantiate can still complete, so retrying it would leave
// multiple live heaps. A failed SDK start requires restarting the application.
function createRuntimeLoader(loadNetwork, loadAccount) {
  let networkLoading = null
  let accountLoading = null
  let network = null
  let account = null
  return {
    async load() {
      if (!networkLoading) networkLoading = Promise.resolve().then(loadNetwork).then(value => { network = value; return value })
      const runtime = await networkLoading
      if (!accountLoading) accountLoading = Promise.resolve().then(() => loadAccount(runtime)).then(value => { account = value; return value })
      return { runtime, accountRuntime: await accountLoading }
    },
    snapshot() {
      const heap = value => value && value.module && value.module.HEAPU8 ? value.module.HEAPU8.byteLength : 0
      return { networkHeapBytes: heap(network), accountHeapBytes: heap(account),
        networkInstances: network ? 1 : 0, accountInstances: account ? 1 : 0,
        senders: network && network.clients || 0, sockets: network && network.hosts ? network.hosts.size : 0 }
    }
  }
}

module.exports = { createRuntimeLoader }