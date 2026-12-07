'use strict'

// 新Cook二进制的既有HTTP兼容回归；不作为网关或微信运行证据。
const fs = require('node:fs')
const path = require('node:path')
const { loadConfig } = require('../lib/config')
const { TestEnvironment } = require('../lib/environment')

async function main() {
  const root = path.resolve(__dirname, '../../..')
  const runId = new Date().toISOString().replace(/[:.]/g, '-') + '-' + process.pid
  const directory = path.join(root, 'src/temp/CookWxTest/reports/T6-http-regression', runId)
  fs.mkdirSync(directory, { recursive: true })
  const report = { runId, environment: {}, events: [] }
  const reporter = { runId: 'http-' + runId, directory, report,
    save() { fs.writeFileSync(path.join(directory, 'result.json'), JSON.stringify(report, null, 2)) },
    event(message) { report.events.push(message); console.log(message) } }
  const controller = new AbortController()
  const config = Object.assign({}, loadConfig(), {
    serverRoot: path.join(root, process.argv.includes('--published') ? 'common/CookServer' :
      'common/NetServerManager/统一网关与账号VIP接入/build/cook/bin'),
    voiceProvider: process.argv.includes('--voice') ? 'windows_sapi' : 'disabled', networkTransport: 'http'
  })
  const environment = new TestEnvironment(config, reporter, controller.signal)
  try {
    environment.prepare()
    await environment.startBackend()
    report.result = await environment.runServerTests(false, controller.signal)
    report.pass = true
  } finally {
    await environment.stop()
    reporter.save()
    console.log('Report: ' + directory)
  }
}

main().catch(error => { console.error(error.stack); process.exitCode = 1 })