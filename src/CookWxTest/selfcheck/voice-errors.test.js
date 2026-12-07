const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const vm = require('node:vm')
const path = require('node:path')

function fixture(prepareMessage) {
  const calls = []
  const missing = '服务器未安装可用的中文男声，请安装声音资源或配置外部语音服务'
  const api = {
    voicePrepare: async () => ({ ok: true, items: [
      { text: '淘米', voiceId: 'one', required: true, status: 'failed', message: prepareMessage ? missing : undefined },
      { text: '煮饭', voiceId: 'two', required: true, status: 'pending' }
    ] }),
    voiceFetch: async id => { calls.push(id); return { ok: false, status: 'failed', errorCode: 'VOICE_FAILED', message: missing } }
  }
  const noop = () => {}
  const config = { NETWORK_TRANSPORT: 'gateway', VOICE_TTS_PROVIDER: 'server', VOICE_TTS_PROVIDER_SERVER: 'server',
    VOICE_SERVER_TTS_PATH: '/api/voice/tts', VOICE_FETCH_MAX_ATTEMPTS: 3 }
  const sandbox = { module: { exports: {} }, console, setTimeout, clearTimeout, wx: { getStorageSync: noop },
    require: name => ({ './api': api, './config': config, './debugLog': { info: noop, warn: noop, error: noop }, './cookGateway': {} })[name] }
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, '../../CookWx/utils/voice.js'), 'utf8'), sandbox)
  return { voice: sandbox.module.exports, calls, missing }
}

test('prepare 返回确定性男声失败时立即保留原因，不请求音频、不回退性别', async () => {
  const { voice, calls, missing } = fixture(true)
  await assert.rejects(voice.preparePlanVoiceTexts(['淘米', '煮饭'], 'male', 2, ''), error => error.message === missing)
  assert.deepEqual(calls, [])
})

test('兼容旧服务：fetch 失败不重复重试，所需语音向页面透传原始错误并停止排队', async () => {
  const { voice, calls, missing } = fixture(false)
  await voice.preparePlanVoiceTexts(['淘米', '煮饭'], 'male', 2, '')
  await assert.rejects(voice.prefetchRequired(['淘米', '煮饭'], 'male', { concurrency: 1, timeoutMs: 1000 }),
    error => error.message === missing)
  assert.deepEqual(calls, ['one'])
})

function httpFixture(failFirst) {
  let downloads = 0
  let fetches = 0
  const noop = () => {}
  const sandbox = { module: { exports: {} }, console, setTimeout, clearTimeout,
    wx: { getStorageSync: noop, downloadFile(options) {
      downloads++
      Promise.resolve().then(() => {
        if (failFirst && downloads === 1) options.fail({ errMsg: 'controlled HTTP failure' })
        else options.success({ statusCode: 200, tempFilePath: '/voice-http-local.wav' })
        options.complete()
      })
      return { abort: noop }
    } },
    require: name => ({
      './api': { voicePrepare: async () => ({ ok: true, items: [
        { text: '淘米', voiceId: 'voice-one', required: true, status: 'ready', audioBytes: 32044,
          audioUrl: 'http://127.0.0.1:5208/audio/test.wav' } ] }),
      voiceFetch: async () => { fetches++; throw new Error('Ready HTTP metadata must not fetch again') } },
      './config': { NETWORK_TRANSPORT: 'gateway', VOICE_TTS_PROVIDER: 'server', VOICE_TTS_PROVIDER_SERVER: 'server',
        VOICE_SERVER_TTS_PATH: '/api/voice/tts' },
      './debugLog': { info: noop, warn: noop, error: noop },
      './cookGateway': { downloadFile() { throw new Error('Audio bytes must not enter gateway file flow') } }
    })[name] }
  vm.runInNewContext(fs.readFileSync(path.resolve(__dirname, '../../CookWx/utils/voice.js'), 'utf8'), sandbox)
  return { voice: sandbox.module.exports, counts: () => ({ downloads, fetches }) }
}

test('已准备的HTTP语音只下载一次，并发预取和再次播放复用本地文件，不再查询网关', async () => {
  const { voice, counts } = httpFixture(false)
  await voice.preparePlanVoiceTexts(['淘米'], 'female', 1, '')
  await Promise.all([voice.prefetchRequired(['淘米'], 'female'), voice.prefetchRequired(['淘米'], 'female')])
  await voice.prefetchRequired(['淘米'], 'female')
  assert.equal(voice.hasCache('淘米', 'female'), true)
  assert.deepEqual(counts(), { downloads: 1, fetches: 0 })
})

test('950 HTTP语音偶发断流自动重试同地址，成功缓存不重新合成或下载', async () => {
  const { voice, counts } = httpFixture(true)
  await voice.preparePlanVoiceTexts(['淘米'], 'female', 1, '')
  await voice.prefetchRequired(['淘米'], 'female')
  assert.equal(voice.hasCache('淘米', 'female'), true)
  await voice.prefetchRequired(['淘米'], 'female')
  assert.deepEqual(counts(), { downloads: 2, fetches: 0 })
})