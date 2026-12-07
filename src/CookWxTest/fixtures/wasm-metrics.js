// Loaded only in the owned test copy, after App registers and before login.
const runtimeClass = require('./network/NetInterfaceRuntime').NetInterfaceRuntime
const runtimeLoad = runtimeClass.load
runtimeClass.load = function(...args) {
  return runtimeLoad.apply(this, args).then(runtime => {
    const metrics = wx.__cookWasmCpu = {}
    Object.keys(runtime.module).filter(name => /^_netInterface(Connection|Link|Tunnel|FileFlow)/.test(name)).forEach(name => {
      let original = runtime.module[name]
      if (typeof original !== 'function') return
      const measured = function(...values) {
        const began = Date.now()
        try { return original.apply(this, values) }
        finally {
          const elapsed = Math.max(0, Date.now() - began)
          // Emscripten replaces the lazy JS export on first entry. Keep the
          // resolved function and restore observation for later real calls.
          if (runtime.module[name] !== measured) { original = runtime.module[name]; runtime.module[name] = measured }
          const metric = metrics[name] = metrics[name] || { calls: 0, milliseconds: 0, maximum: 0 }
          metric.calls++; metric.milliseconds += elapsed; metric.maximum = Math.max(metric.maximum, elapsed)
        }
      }
      runtime.module[name] = measured
    })
    return runtime
  })
}