'use strict'

const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const { createHash } = require('node:crypto')
const { spawnSync } = require('node:child_process')
const { TestEnvironment } = require('../../CookWxTest/lib/environment')
const defaults = require('../../CookWxTest/config.example.json')

async function main() {
  const repo = path.resolve(__dirname, '../../..')
  const executable = path.resolve(process.argv[2] || path.join(repo, 'common/CookServer/CookServer1.1.exe'))
  fs.accessSync(executable)
  const config = { ...defaults, tempRoot: path.join(repo, 'src/temp/CookServerTest'),
    mysqlPort: 35941, redisPort: 35942, serverPort: 35943, gatewayOnly: true, startupTimeoutMs: 120000 }
  fs.mkdirSync(config.tempRoot, { recursive: true })
  const directory = fs.mkdtempSync(path.join(config.tempRoot, 'redis-recovery-'))
  const env = new TestEnvironment(config, { directory, runId: path.basename(directory), event: console.log }, new AbortController().signal)
  for (const subdir of ['mysql/data', 'mysql/tmp', 'redis']) fs.mkdirSync(path.join(directory, subdir), { recursive: true })
  function invoke(program, args, input) {
    const run = spawnSync(program, args, { cwd: directory, input, timeout: 30000, windowsHide: true })
    if (run.error) throw run.error
    assert.equal(run.status, 0, String(run.stderr))
    return run.stdout
  }
  const sql = query => invoke(path.join(config.mysqlHome, 'bin/mysql.exe'), ['--no-defaults', '--protocol=TCP',
    '--host=127.0.0.1', '--port=' + config.mysqlPort, '--user=root', '--skip-password', '-BN', '-e', query]).toString().trim()
  const redis = (args, input) => invoke(path.join(config.redisHome, 'redis-cli.exe'),
    ['-h', '127.0.0.1', '-p', String(config.redisPort), '-n', '3', '--raw', ...args], input)
  const ini = path.join(directory, '恢复配置.ini')
  const backup = path.join(directory, '快照备份.json')
  const report = path.join(directory, '核对报告.json')
  const key = 'fixture:account_store:'
  const body = key + 'snapshot'
  const version = key + 'version'
  const payload = Buffer.from([0, 34, 92, 0xff, 0x80, 0, 10])
  const oldValue = Buffer.from([0, 0xff, 42])
  const read = name => JSON.parse(fs.readFileSync(name, 'utf8'))
  function recover(ok, expected, backupPath = backup, reportPath = report, configPath = ini) {
    const run = spawnSync(executable, ['--reconcile-redis', '--cook-config', configPath, '--backup', backupPath,
      '--report', reportPath], { cwd: directory, encoding: 'utf8', timeout: 30000, windowsHide: true })
    if (run.error) throw run.error
    assert.equal(run.status, ok ? 0 : 1, run.stderr + run.stdout)
    if (expected) assert.match(run.stderr, expected)
  }
  try {
    await env.startBackend()
    fs.writeFileSync(ini, '[MySQL]\nHost=127.0.0.1\nPort=' + config.mysqlPort +
      '\nUser=root\nDatabase=recovery\n[Redis]\nHost=127.0.0.1\nPort=' + config.redisPort + '\nDbIndex=3\nKeyPrefix=fixture:\n')
    sql('CREATE DATABASE recovery; CREATE TABLE recovery.cook_state_snapshot (snapshotKey VARCHAR(64) PRIMARY KEY,' +
      ' snapshotValue LONGBLOB NOT NULL, updateVersion BIGINT NOT NULL)')
    recover(false, /Cannot read the specified/, backup, report, ini + '.missing')
    recover(false, /read the account_store/)
    assert.ok(!fs.existsSync(backup) && !fs.existsSync(report))
    sql("INSERT INTO recovery.cook_state_snapshot VALUES ('account_store', X'" + payload.toString('hex') + "', 9007199254740992)")
    redis(['SET', 'unrelated', 'untouched'])
    redis(['-x', 'SET', body], oldValue)
    redis(['PEXPIRE', body, '600000'])
    redis(['SET', version, '9007199254740993'])
    recover(false, /version is newer/)
    let before = read(backup)
    assert.equal(before[0].value, oldValue.toString('base64'))
    assert.ok(before[0].ttlMilliseconds > 0 && before[0].ttlMilliseconds <= 600000)
    assert.equal(before[1].ttlMilliseconds, -1)
    assert.equal(redis(['GET', version]).toString().trim(), '9007199254740993')
    assert.ok(!fs.existsSync(report))
    recover(false, /Backup path/)
    fs.unlinkSync(backup)
    recover(false, /Report path/, backup, backup)
    assert.ok(!fs.existsSync(backup))
    redis(['SET', version, 'bad'])
    recover(false, /Invalid Redis version/)
    fs.unlinkSync(backup)
    redis(['DEL', body, version])
    recover(true)
    before = read(backup)
    assert.deepEqual(before, [body, version].map(key => ({ key, value: null, ttlMilliseconds: -2 })))
    assert.deepEqual(read(report), { snapshotVersion: 9007199254740992, snapshotBytes: payload.length,
      sha256: createHash('sha256').update(payload).digest('hex'), mysqlMatchesRedis: true,
      rdbSaved: true, keysUpdated: [body, version], otherKeysUntouched: true })
    // Windows redis-cli can truncate raw stdout at a NUL; inspect the actual Redis bytes on its side.
    assert.equal(redis(['EVAL', 'return redis.sha1hex(redis.call("GET", KEYS[1]))', '1', body]).toString().trim(),
      createHash('sha1').update(payload).digest('hex'))
    assert.equal(redis(['GET', 'unrelated']).toString().trim(), 'untouched')
    assert.ok(fs.statSync(path.join(directory, 'redis/dump.rdb')).size > 0)
    assert.equal(sql('SELECT HEX(snapshotValue) FROM recovery.cook_state_snapshot'), payload.toString('hex').toUpperCase())
    fs.unlinkSync(backup)
    recover(false, /Report path/)
    assert.ok(!fs.existsSync(backup))
    fs.unlinkSync(report)
    redis(['-x', 'SET', body], Buffer.alloc(0))
    recover(true)
    assert.equal(read(backup)[0].value, '')
    fs.unlinkSync(backup)
    fs.unlinkSync(report)
    redis(['ACL', 'SETUSER', 'default', '-save'])
    recover(false, /persistence was not confirmed/)
    assert.ok(fs.existsSync(backup) && !fs.existsSync(report))
    console.log('Redis recovery integration passed')
  } finally {
    await env.stop()
    // mkdtemp created this exact run; reclaim its private MySQL data after every child exits.
    const owned = fs.realpathSync(directory)
    if (env.children.every(({ child }) => child.exitCode != null || child.signalCode != null) &&
        path.dirname(owned) === fs.realpathSync(config.tempRoot) && path.basename(owned).startsWith('redis-recovery-')) {
      fs.rmSync(owned, { recursive: true })
    }
  }
}

main().catch(error => { console.error(error); process.exitCode = 1 })
