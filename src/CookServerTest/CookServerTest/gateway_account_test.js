'use strict'

const assert = require('node:assert/strict')
const path = require('node:path')
const { execFileSync } = require('node:child_process')
const A = require('../../CookWxTest/lib/wasmProject').load('cache/AccountProtocol')

function solve(text) {
  const match = /^(-?\d+) ([+*-]) (-?\d+) = \?$/.exec(text)
  assert.ok(match, 'Unexpected test-channel question')
  const left = Number(match[1]), right = Number(match[3])
  return match[2] === '+' ? left + right : match[2] === '-' ? left - right : left * right
}

// This requires the existing exclusively owned loopback MySQL fixture. Never
// point the expiry fixture at the production database or change its clock.
async function run(client, reporter, environment, login, password) {
  const port = environment.config.mysqlPort
  assert.ok(Number.isInteger(port) && port !== 3306 && port >= 1024)
  assert.ok(path.resolve(environment.root).startsWith(path.resolve(__dirname, '../../temp/CookWxTest') + path.sep))
  const uid = client.snapshot().userId
  assert.match(uid, /^u_[a-f0-9]{32}$/)
  const sql = statement => execFileSync(path.join(environment.config.mysqlHome, 'bin/mysql.exe'), [
    '--no-defaults', '--protocol=TCP', '--host=127.0.0.1', '--port=' + port, '--user=root',
    '--batch', '--skip-column-names', 'account_gateway_test', '--execute=' + statement
  ], { windowsHide: true, timeout: 10000, encoding: 'utf8' }).trim()
  const record = (id, name) => { reporter.report.cases.push({ id, name, pass: true }); reporter.save() }

  const status = await client.vip.status()
  assert.equal(status.math, true)
  assert.equal(client.snapshot().vipLevel, 0)
  const first = await client.vip.create()
  const same = await client.vip.create()
  assert.equal(first.id, same.id)
  assert.equal(first.duration, 180)
  assert.equal(sql(`SELECT count(*) FROM account_orders WHERE user_id='${uid}';`), '1')
  record(94, 'VIP0 authenticated account creates one product100 180-second test order; repeated create reuses it')

  await assert.rejects(client.vip.answer(String(solve(first.question) + 1)), { accountResult: A.ACCOUNT_WRONG_ANSWER })
  assert.equal(client.vip.snapshot().attempts, first.attempts - 1)
  const next = await client.vip.refreshQuestion()
  assert.notEqual(next.questionId, first.questionId)
  assert.equal(next.attempts, 5)
  record(95, 'Wrong answer updates actual attempts; refresh replaces actual question without granting membership')

  const fulfilled = await client.vip.answer(String(solve(next.question)))
  assert.equal(fulfilled.state, A.ACCOUNT_ORDER_FULFILLED)
  assert.equal(client.snapshot().userCategory, 'vip')
  assert.equal(client.snapshot().vipLevel, 1)
  assert.ok(client.snapshot().vipRemainingSeconds > 165 && client.snapshot().vipRemainingSeconds <= 180)
  const confirmed = await client.request({ url: '/api/auth/session' })
  assert.equal(confirmed.data.account.vipUntil, fulfilled.fulfilledUntil)
  assert.equal(confirmed.data.account.vipLevel, 1)
  assert.equal(confirmed.data.account.role, 'user')
  const repeated = await client.vip.answer(String(solve(next.question)))
  assert.equal(repeated.fulfilledUntil, fulfilled.fulfilledUntil)
  assert.equal(sql(`SELECT count(*) FROM account_confirmations WHERE order_id='${fulfilled.id}';`), '1')
  assert.equal(sql(`SELECT count(*) FROM account_vip WHERE user_id='${uid}' AND product<>100;`), '0')
  record(96, 'Account-confirmed VIP1 appears in Cook response, does not grant admin or other-product VIP, repeated answer adds no time')

  client.disconnect()
  assert.equal(client.snapshot().userCategory, 'invalid')
  const resumed = await client.request({ url: '/api/auth/session' })
  assert.equal(resumed.data.account.userCategory, 'vip')
  assert.equal(client.snapshot().userId, uid)
  assert.equal((await client.vip.query()).id, fulfilled.id)
  await client.logout()
  const signedIn = await client.signIn(login, password, '', false)
  assert.equal(signedIn.account.userId, uid)
  assert.equal(signedIn.account.vipLevel, 1)
  assert.equal(client.snapshot().vipUntil, fulfilled.fulfilledUntil)
  record(97, 'Warm reconnect needs actual proof; explicit logout/password login retains same UID and server-owned VIP')

  const pending = await client.vip.create()
  assert.notEqual(pending.id, fulfilled.id)
  assert.equal((await client.vip.cancel()).state, A.ACCOUNT_ORDER_CANCELLED)
  assert.equal((await client.vip.query()).state, A.ACCOUNT_ORDER_CANCELLED)
  assert.equal(client.snapshot().vipUntil, fulfilled.fulfilledUntil)
  record(98, 'New explicit order can be cancelled; cancellation cannot revoke or extend existing membership')

  // A controlled persisted expiry covers the real server-clock boundary in a
  // few seconds. This is not a claim of waiting all 180 seconds wall-clock.
  sql(`UPDATE account_vip SET level=3,until_utc=UNIX_TIMESTAMP()+2 WHERE user_id='${uid}' AND product=100;`)
  await client.accountFields(A.ACCOUNT_QUERY_STATE)
  await new Promise(resolve => setTimeout(resolve, 3200))
  assert.equal(client.snapshot().userCategory, 'normal')
  assert.equal(client.snapshot().vipLevel, 0)
  const expired = await client.request({ url: '/api/auth/session' })
  assert.equal(expired.data.account.userCategory, 'normal')
  assert.equal(expired.data.account.vipLevel, 0, 'Cook must not expose an expired historical VIP3 as active level')
  const rawExpired = JSON.parse(Buffer.from(expired.bytes).toString('utf8'))
  assert.equal(rawExpired.account.vipLevel, 0, 'Raw Cook response must normalize expired membership before the client overlays its state')
  record(99, 'Controlled isolated persisted expiry: client and Cook server both return ordinary VIP0 for historical VIP3')

  await client.logout()
  assert.equal(client.snapshot().userCategory, 'invalid')
  assert.equal(client.vip.snapshot(), null)
  record(100, 'Logout clears online identity and in-memory member order; a different account cannot inherit it')
}

module.exports = { run, solve }
