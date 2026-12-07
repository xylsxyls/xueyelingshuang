'use strict'
const fs = require('node:fs')
const path = require('node:path')
const assert = require('node:assert/strict')
const { loadConfig } = require('../../CookWxTest/lib/config')
const { TestEnvironment } = require('../../CookWxTest/lib/environment')

// Existing C++ business suite plus real concurrent HTTP requests. Account and
// gateway integration belongs to the separate actual Wasm/TCP test batch.
async function main() {
  const args = Object.fromEntries(process.argv.slice(2).map(value => {
    const split = value.indexOf('='); assert.ok(split > 0); return [value.slice(0, split), value.slice(split + 1)]
  }))
  assert.deepEqual(Object.keys(args).sort(), ['--bin', '--output'])
  const output = path.resolve(args['--output']); assert.ok(!fs.existsSync(output))
  fs.mkdirSync(output, { recursive: true })
  const report = { pass: false, boundary: 'Legacy HTTP business implementation regression, not unified Account login' }
  const reporter = { runId: 'legacy-regression-' + Date.now() + '-' + process.pid, directory: output, report,
    event: value => console.log(value), save: () => fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify(report, null, 2)) }
  const config = { ...loadConfig(), serverRoot: path.resolve(args['--bin']), voiceProvider: 'windows_sapi', uniqueProject: true,
    serverTestExecutable: path.resolve(args['--bin'], 'CookServerTest1.1.exe'),
    serverStressThreads: 16, serverStressLoops: 50, serverArguments: ['--http-only', '--run-for-ms=600000'] }
  const environment = new TestEnvironment(config, reporter, new AbortController().signal)
  try {
    environment.prepare()
    fs.appendFileSync(path.join(environment.serverPath, 'CookServer.ini'), '\r\n[VideoOptimize]\r\nEnabled=false\r\n[VideoHttp]\r\nEnabled=false\r\n')
    await environment.startBackend()
    await environment.runServerTests(true, new AbortController().signal)
    report.pass = true
  } finally { await environment.stop(); reporter.save() }
}
main().catch(error => { console.error(error.stack); process.exitCode = 1 })