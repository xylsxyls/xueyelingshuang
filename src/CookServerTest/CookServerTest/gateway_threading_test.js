'use strict'

const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const assert = require('node:assert/strict')
const { performance } = require('node:perf_hooks')
const http = require('node:http')
const { until } = require('../../CookWxTest/lib/wait')

function configure(serverDirectory, output) {
  const control = path.join(output, 'controlled-voice')
  fs.mkdirSync(control)
  const quote = value => `"${value}"`
  const executable = path.join(output, 'voice-fixture-node.exe')
  fs.copyFileSync(process.execPath, executable)
  const command = `${quote(executable)} ${quote(path.join(__dirname, 'voice_fixture.js'))} ` +
    `--audio={audioFile} --text-file={textFile} --control=${quote(control)}`
  const ini = path.join(serverDirectory, 'CookServer.ini')
  let text = fs.readFileSync(ini, 'utf8')
  text = text.replace(/^TtsProvider=.*$/m, 'TtsProvider=command_wav')
  text = text.replace(/^\[Voice\]\s*$/m, '[Voice]\nCommandTemplate=' + command)
  fs.writeFileSync(ini, text)
  return control
}

async function run(client, createClient, reporter, environment, cook, control) {
  const report = reporter.report
  const release = path.join(control, 'release')
  const marker = 'task-' + crypto.randomBytes(5).toString('hex')
  const pending = []
  let other
  const started = () => fs.readdirSync(control).filter(name => name.endsWith('.started.json'))
    .map(name => JSON.parse(fs.readFileSync(path.join(control, name), 'utf8')))
  const running = label => started().find(item => item.text === label)
  const gate = open => {
    if (open) fs.writeFileSync(release, '')
    else if (fs.existsSync(release)) fs.unlinkSync(release)
  }
  const invoke = (label, extra = {}) => {
    const promise = client.request(Object.assign({ url: '/api/voice/tts', method: 'POST', timeout: 20000,
      data: { text: label, gender: 'female' } }, extra))
    // Attach rejection handling immediately; intentional cancel is not an unhandled rejection.
    const observed = promise.then(response => ({ response }), error => ({ error }))
    pending.push(observed)
    return observed
  }
  const expectOk = (response, label) => {
    assert.equal(response.statusCode, 200, label)
    assert.equal(response.data.ok, true, label)
    return response.data
  }
  const expectStopped = async pid => until(() => {
    try { process.kill(pid, 0); return false }
    catch (error) { if (error.code === 'ESRCH') return true; throw error }
  }, 'owned TTS command stopped', 5000)
  try {
    const firstLabel = marker + '-first'
    let firstDone = false
    const first = invoke(firstLabel).then(value => { firstDone = true; return value })
    await until(() => running(firstLabel), 'first controlled speech started', 8000)
    const began = performance.now()
    const account = expectOk(await client.request({ url: '/api/account', timeout: 3000 }), 'account during held speech')
    assert.equal(firstDone, false, 'Business must finish before the held speech is released')
    assert.equal(fs.existsSync(release), false)
    const secondLabel = marker + '-second'
    const second = invoke(secondLabel)
    await until(() => running(secondLabel), 'two separate finite speech Tasks executing', 8000)
    const independent = await Promise.all([
      client.request({ url: '/api/recipes', timeout: 3000, data: { scope: 'catalog' } }),
      client.request({ url: '/api/plan/preview', method: 'POST', timeout: 3000, data: { recipeIds: ['cook_000001'] } }),
      client.request({ url: '/api/videos/playback', timeout: 3000, data: { videoId: 'cook_000001' } })
    ])
    independent.forEach(response => expectOk(response, 'independent request while both speech workers are held'))
    assert.equal(firstDone, false)
    const interactiveMilliseconds = performance.now() - began
    gate(true)
    const firstResult = await first
    const secondResult = await second
    assert.ok(!firstResult.error && !secondResult.error)
    const audio = expectOk(firstResult.response, 'first speech')
    expectOk(secondResult.response, 'second speech')
    assert.match(audio.audioUrl, /^http:\/\/127\.0\.0\.1:\d+\/audio\/[0-9a-f]{64}\.wav$/)
    assert.equal(audio.audioBase64, undefined, 'Audio bytes are never copied into the control IPC response')
    const httpBegan = performance.now()
    const bytes = await new Promise((resolve, reject) => {
      const request = http.get(audio.audioUrl, response => {
        if (response.statusCode !== 200 || response.headers['content-type'] !== 'audio/wav') {
          response.resume()
          reject(new Error(`Audio HTTP response: ${response.statusCode}, ${response.headers['content-type']}`))
          return
        }
        const chunks = []
        response.on('data', chunk => chunks.push(chunk))
        response.once('end', () => resolve(Buffer.concat(chunks)))
        response.once('error', reject)
      })
      request.setTimeout(5000, () => request.destroy(new Error('Audio HTTP download timed out')))
      request.once('error', reject)
    })
    const audioHttpMilliseconds = performance.now() - httpBegan
    const gatewayBegan = performance.now()
    const gatewayAudio = await client.files.download({ url: 'cook://gateway/api/voice/audio?key=' + encodeURIComponent(audio.audioKey), timeout: 10000 })
    assert.deepEqual(fs.readFileSync(gatewayAudio.filePath), bytes, 'Same file bytes over both paths for isolated transport comparison')
    const audioGatewayMilliseconds = performance.now() - gatewayBegan
    const childPid = Number(/COOK_VIDEO_HTTP_READY port=\d+ pid=(\d+)/.exec(
      fs.readFileSync(path.join(reporter.directory, 'cook-v3.log'), 'utf8'))[1])
    assert.equal(running(firstLabel).parentPid, childPid, 'HTTP process itself launches the TTS engine')
    assert.equal(bytes.length, 32044)
    assert.equal(bytes.subarray(0, 4).toString(), 'RIFF')
    assert.equal(bytes.subarray(8, 12).toString(), 'WAVE')
    const warm = expectOk((await invoke(firstLabel)).response, 'same cached speech')
    assert.equal(warm.cacheHit, true)
    assert.equal(warm.audioUrl, audio.audioUrl)
    assert.equal(started().filter(value => value.text === firstLabel).length, 1, 'Identical speech is not generated twice')
    const prepared = expectOk(await client.request({ url: '/api/voice/prepare', method: 'POST',
      data: { planId: marker + '-warm', texts: [firstLabel], gender: 'female', requiredCount: 1 } }), 'prepare warm voice')
    const voiceId = prepared.items[0].voiceId
    const fetched = expectOk(await client.request({ url: '/api/voice/fetch', method: 'POST',
      data: { voiceId, waitMilliseconds: 3000 } }), 'warm prepared fetch')
    assert.equal(fetched.audioKey, audio.audioKey)
    for (let batch = 0; batch < 16; batch++) {
      await Promise.all(Array.from({ length: 4 }, (_, index) => client.request({ url: '/api/voice/prepare', method: 'POST',
        data: { planId: marker + '-reuse-' + (batch * 4 + index), texts: [firstLabel], gender: 'female', requiredCount: 1 }
      }).then(response => {
        const result = expectOk(response, 'repeated warm plan')
        assert.equal(result.items[0].voiceId, voiceId)
      })))
    }
    const retained = expectOk(await client.request({ url: '/api/voice/fetch', method: 'POST',
      data: { voiceId, waitMilliseconds: 3000 } }), 'fetch after scheduling metadata reclamation')
    assert.equal(retained.audioKey, audio.audioKey)
    assert.equal(started().filter(value => value.text === firstLabel).length, 1)
    const invalid = expectOk(await client.request({ url: '/api/voice/prepare', method: 'POST',
      data: { planId: marker + '-too-long', texts: ['x'.repeat(2050)], gender: 'female', requiredCount: 1 } }), 'prepare rejected synthesis')
    for (let repeat = 0; repeat < 2; repeat++) {
      const failure = await client.request({ url: '/api/voice/fetch', method: 'POST',
        data: { voiceId: invalid.items[0].voiceId, waitMilliseconds: 3000 } })
      assert.equal(failure.statusCode, 200)
      assert.equal(failure.data.errorCode, 'VOICE_FAILED')
      assert.match(failure.data.message, /too long/)
    }
    report.cases.push({ id: 975, name: '64份已缓存语音计划重复准备并回收派发表，原voiceId及音频仍可复用', pass: true })
    report.cases.push({ id: 89, name: '慢语音有限CTask并行，账户、菜谱、排程及HTTP地址在释放语音前完成', pass: true,
      interactiveMilliseconds, audioBytes: bytes.length, audioHttpMilliseconds, audioGatewayMilliseconds })

    other = createClient()
    const login = 'task_' + crypto.randomBytes(7).toString('hex')
    const signed = await other.signIn(login, crypto.randomBytes(12).toString('hex'), 'Other Task User', true)
    const identities = [account.account.userId, signed.account.userId]
    assert.notEqual(identities[0], identities[1])
    for (let round = 0; round < 4; round++) {
      await Promise.all([client, other].map((target, index) => target.request({ url: '/api/users/profile/update', method: 'POST',
        data: { introduction: `user-${index}-${round}` } }).then(response => expectOk(response, 'own profile write'))))
      await Promise.all([client, other].map(async (target, index) => {
        const [own, profile] = await Promise.all([
          target.request({ url: '/api/account' }),
          target.request({ url: '/api/users/profile', data: { userId: identities[index] } })
        ])
        assert.equal(expectOk(own, 'own account').account.userId, identities[index])
        const info = expectOk(profile, 'own profile').profile
        assert.equal(info.userId, identities[index])
        assert.equal(info.introduction, `user-${index}-${round}`)
      }))
    }
    report.cases.push({ id: 90, name: '两个真实账户并发写简介和读私有状态，无请求身份串用', pass: true, rounds: 4 })

    gate(false)
    const runningLabel = marker + '-cancel-running'
    const queuedLabel = marker + '-cancel-queued'
    const holdingLabel = marker + '-holding'
    let runningPending
    let queuedPending
    const cancelled = invoke(runningLabel, { onPending: value => { runningPending = value } })
    const holding = invoke(holdingLabel)
    await until(() => running(runningLabel) && running(holdingLabel), 'two workers occupied before queued cancellation', 8000)
    const queued = invoke(queuedLabel, { onPending: value => { queuedPending = value } })
    await until(() => !!queuedPending && !!runningPending, 'actual SDK requests accepted', 3000)
    queuedPending.cancel()
    runningPending.cancel()
    assert.ok((await queued).error)
    assert.ok((await cancelled).error)
    await expectStopped(running(runningLabel).pid)
    const before = client.snapshot().sessionMarker
    expectOk(await client.request({ url: '/api/account', timeout: 3000 }), 'account after cancellation')
    assert.equal(client.snapshot().sessionMarker, before)
    gate(true)
    expectOk((await holding).response, 'uncancelled speech remains valid')
    assert.equal(running(queuedLabel), undefined, 'Cancelled queued Task must never start a command')
    gate(false)
    const oldLabel = marker + '-old-generation'
    const old = invoke(oldLabel)
    await until(() => running(oldLabel), 'speech active before foreground disconnect', 8000)
    client.disconnect()
    reporter.event('已主动断开有在途语音的客户端，等待旧请求结束')
    assert.ok((await old).error)
    reporter.event('旧请求已结束，开始核验新连接')
    const resumed = expectOk(await client.request({ url: '/api/auth/session', timeout: 5000 }), 'fresh generation after disconnect')
    assert.equal(resumed.account.userId, identities[0])
    reporter.event('新连接已恢复，检查旧语音进程退出')
    await expectStopped(running(oldLabel).pid)
    gate(true)
    report.cases.push({ id: 91, name: '排队和运行中取消、断代恢复，不执行取消项且旧结果不串会话', pass: true })

    const media = await Promise.all([
      client.files.download({ url: 'cook://gateway/api/videos/segment?videoId=cook_000001&startSeconds=0&durationSeconds=3', timeout: 15000 }),
      other.files.download({ url: 'cook://gateway/api/videos/segment?videoId=cook_000001&startSeconds=0&durationSeconds=3', timeout: 15000 }),
      client.request({ url: '/api/account', timeout: 3000 })
    ])
    const left = fs.readFileSync(media[0].filePath)
    const right = fs.readFileSync(media[1].filePath)
    assert.equal(left.subarray(4, 8).toString(), 'ftyp')
    assert.deepEqual(left, right, 'Concurrent identical legacy segment output is not overwritten')
    expectOk(media[2], 'account during media tasks')
    const posters = await Promise.all([client, other].map(target => target.files.download({
      url: 'cook://gateway/api/videos/poster?videoId=cook_000001', timeout: 15000 })))
    posters.forEach(value => assert.equal(fs.readFileSync(value.filePath).subarray(0, 2).toString('hex'), 'ffd8'))
    report.cases.push({ id: 93, name: '同视频片段和封面并发，媒体字节及普通账户请求正确', pass: true })

    gate(false)
    const closeLabel = marker + '-shutdown'
    const closing = invoke(closeLabel)
    await until(() => running(closeLabel), 'held command before owned server shutdown', 8000)
    const closeBegan = performance.now()
    fs.writeFileSync(path.join(reporter.directory, 'cook.stop'), '')
    await environment.completed(cook, 8000)
    await closing
    await expectStopped(running(closeLabel).pid)
    await expectStopped(childPid)
    report.cases.push({ id: 92, name: '未释放语音时关闭CookServer，回收有限Task与外部语音进程', pass: true,
      shutdownMilliseconds: performance.now() - closeBegan })
  } finally {
    gate(true)
    if (other) other.dispose()
    await Promise.allSettled(pending)
  }
}

module.exports = { configure, run }