'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const root = path.resolve(__dirname, '../../CookWx')
const flush = () => new Promise(resolve => setImmediate(resolve))

// Run the production component and descriptor adapter. Only the WeChat video
// context, the gateway reply and the local file cache are supplied by the host.
function fixture(t, options = {}) {
  const config = require(path.join(root, 'utils/config'))
  const state = { connected: true, userId: 'u', sessionMarker: 'u:1' }
  let notify, component, serial = 0
  const requests = [], files = new Map(), pins = new Set(), commands = [], events = [], timers = new Map()
  const gateway = { snapshot: () => state, subscribe(fn) { notify = fn; return () => { notify = null } } }
  const cache = { snapshot: () => ({}), async acquire(owner, video, record) {
    const key = [owner, video, record.cacheKey].join('/')
    if (!files.has(key)) files.set(key, '/local/' + files.size + '.mp4')
    const handle = { path: files.get(key), release() { assert.ok(pins.delete(handle), 'pin released twice') } }
    pins.add(handle); return handle
  } }
  const api = { getVideoPlayback(query) {
    return new Promise((resolve, reject) => requests.push({ query, resolve, reject }))
  } }
  const module = { exports: {} }
  vm.runInNewContext(fs.readFileSync(path.join(root, 'utils/videoClipSource.js'), 'utf8'), {
    module, require: name => ({ './api': api, './config': config, './cookGateway': gateway, './httpMediaCache': cache })[name]
  })
  vm.runInNewContext(fs.readFileSync(path.join(root, 'components/cachedVideoPlayer/cachedVideoPlayer.js'), 'utf8'), {
    Component: value => { component = value }, require: name => ({ config, cookGateway: gateway, httpMediaCache: cache,
      videoClipSource: module.exports })[name.split('/').pop()],
    setTimeout(fn, ms) { timers.set(++serial, { fn, ms }); return serial }, clearTimeout: id => timers.delete(id),
    wx: { createVideoContext(id) { const context = {}
      for (const op of ['play', 'stop', 'seek', 'pause']) context[op] = () => commands.push([id, op])
      return context
    } }
  })
  const owner = { ...component.methods, properties: { videoId: 'v', index: 0, active: true, autoplay: true,
    loop: false, ...options }, data: {}, setData(data, done) { Object.assign(this.data, data); if (done) done() },
    triggerEvent(name, detail) { events.push({ name, detail }) } }
  component.lifetimes.ready.call(owner)
  const detach = () => { if (owner._alive) component.lifetimes.detached.call(owner) }
  t.after(() => { detach(); assert.equal(pins.size, 0) })
  async function deliver(request = requests.at(-1), override = {}) {
    const { segmentIndex: i, initialSeconds, nextSeconds } = request.query.data
    const start = i ? initialSeconds + (i - 1) * nextSeconds : 0
    request.resolve({ ok: true, version: 'v1', cacheKey: 'clip' + i, segmentIndex: i, initialSeconds, nextSeconds,
      expiresInSeconds: 300, durationMilliseconds: 18000, startMilliseconds: start * 1000,
      endMilliseconds: Math.min(18, start + (i ? nextSeconds : initialSeconds)) * 1000,
      actualStartMilliseconds: start * 1000, url: 'https://example.invalid/secret-ticket', ...override })
    await flush()
  }
  function native(method, id = owner.data.slots.at(-1).id, currentTime = 0) {
    owner[method]({ currentTarget: { dataset: { token: id } }, detail: { currentTime } })
  }
  function timer(ms) {
    const item = [...timers].find(([, x]) => x.ms === ms)
    assert.ok(item, 'missing timer ' + ms); timers.delete(item[0]); item[1].fn()
  }
  return { owner, component, requests, commands, events, pins, files, timers, config, state, native, timer, deliver,
    notify: () => notify(state), detach }
}

test('解码器仅接收本地文件；重复播放、元数据及暂停恢复不重复定位、下载或切换节点', async t => {
  const f = fixture(t); f.owner.play(); assert.equal(f.requests.length, 1)
  await f.deliver(); const id = f.owner.data.slots[0].id
  f.native('onMetadata', id); f.native('onTime', id, 0); f.native('onMetadata', id); f.owner.play()
  assert.deepEqual(f.commands, [[id, 'play']]); assert.equal(f.owner.data.slots[0].path, '/local/0.mp4')
  f.owner.pause(); f.owner.play(); assert.deepEqual(f.commands.slice(-2), [[id, 'pause'], [id, 'play']])
  assert.equal(f.files.size, 1); assert.doesNotMatch(JSON.stringify(f.owner.resourceSnapshot()), /ticket/)
})

test('首段和后续段在配置的时刻预取，进入下一段保持整条视频时间轴', async t => {
  const f = fixture(t); await f.deliver(); const first = f.owner.data.slots[0].id
  f.native('onMetadata', first); f.native('onTime', first, 0); f.native('onTime', first, 1)
  f.native('onTime', first, 2); assert.equal(f.requests.length, 2)
  await f.deliver(); const second = f.owner.data.slots[1].id; f.native('onMetadata', second)
  f.native('onEnded', first); assert.equal(f.owner.data.current, second); assert.equal(f.pins.size, 1)
  f.native('onTime', second, 0); f.native('onTime', second, 3); assert.equal(f.requests.length, 3)
  assert.equal(f.requests[2].query.data.segmentIndex, 2); assert.equal(f.owner.currentPosition(), 6)
})

test('快速拖动只加载最终目标；旧帧不能确认新位置；回拖复用原文件', async t => {
  const f = fixture(t); await f.deliver(); const first = f.owner.data.slots[0].id
  f.native('onMetadata', first); f.native('onTime', first, 0)
  f.owner.seek(5); f.owner.seek(15); f.timer(f.config.VIDEO_SEEK_PLAY_DELAY_MS)
  assert.equal(f.requests.length, 2); assert.equal(f.requests[1].query.data.segmentIndex, 3)
  await f.deliver(); const last = f.owner.data.slots.at(-1).id
  assert.equal(f.owner.data.slots.at(-1).initial, 2)
  f.native('onMetadata', last); f.native('onTime', first, 2); f.native('onTime', last, 0)
  assert.equal(f.events.filter(e => e.name === 'seekcomplete').length, 0)
  f.native('onTime', last, 2); assert.equal(f.events.find(e => e.name === 'seekcomplete').detail.position, 15)
  f.owner.seek(0); f.timer(f.config.VIDEO_SEEK_PLAY_DELAY_MS); await flush()
  assert.equal(f.files.size, 2); assert.equal(f.requests.length, 2)
})

test('隐藏、销毁和切换视频丢弃晚到的文件，隐藏时播放及拖动都不发请求', async t => {
  const f = fixture(t); f.owner.properties.videoId = 'other'; f.owner.changeSource()
  assert.equal(f.requests.length, 2); await f.deliver(f.requests[0]); assert.equal(f.pins.size, 0)
  f.component.pageLifetimes.hide.call(f.owner); await f.deliver(f.requests[1])
  f.owner.play(); f.owner.seek(5); assert.equal(f.pins.size, 0); assert.equal(f.requests.length, 2)
  assert.equal(f.owner.data.slots.length, 0); f.detach()
})

test('断线立即释放旧用户的解码节点；恢复并换号后重新申请授权', async t => {
  const f = fixture(t); await f.deliver(); const id = f.owner.data.slots[0].id; f.native('onMetadata', id)
  f.state.connected = false; f.notify(); assert.equal(f.pins.size, 0); assert.equal(f.owner.data.slots.length, 0)
  f.state.connected = true; f.state.userId = 'second'; f.state.sessionMarker = 'second:2'; f.notify()
  await f.deliver(); assert.equal(f.files.size, 2); f.native('onError', id)
  assert.equal(f.events.filter(e => e.name === 'error').length, 0)
})

test('未激活、无效返回和解码超时均不会导致自动重复下载', async t => {
  const f = fixture(t, { active: false }); assert.equal(f.requests.length, 0)
  f.owner.properties.active = true; f.owner.play(); await f.deliver(undefined, { endMilliseconds: -1 })
  assert.equal(f.events.at(-1).name, 'error'); assert.equal(f.requests.length, 1); assert.equal(f.files.size, 0)
  f.owner.play(); await f.deliver(); f.timer(f.config.VIDEO_DECODER_OPERATION_TIMEOUT_MS)
  assert.equal(f.events.at(-1).name, 'error'); assert.equal(f.requests.length, 2)
})

test('后台准备有限退避，暂停取消轮询，重试成功后才把片段交给解码器', async t => {
  const f = fixture(t); await f.deliver(undefined, { ready: false, processingState: 'processing' })
  assert.equal(f.files.size, 0); assert.equal(f.timers.size, 1)
  f.owner.pause(); assert.equal(f.timers.size, 0)
  f.owner.play(); await f.deliver(undefined, { ready: false, processingState: 'queued' })
  f.timer(3000); await f.deliver(); assert.equal(f.files.size, 1)
  f.detach(); assert.equal(f.pins.size, 0)
})

test('过期片段租约不能启动解码；重新获取租约后沿用内容版本', async t => {
  const f = fixture(t)
  await f.deliver(undefined, { expiresInSeconds: 0 })
  assert.equal(f.files.size, 0); assert.equal(f.owner.data.slots.length, 0)
  f.owner.play(); await f.deliver()
  assert.equal(f.files.size, 1); assert.equal(f.owner.data.slots.length, 1)
})

test('静默预取失败不打断当前片段，到边界再请求一次', async t => {
  const f = fixture(t); await f.deliver(); const id = f.owner.data.slots[0].id
  f.native('onMetadata', id); f.native('onTime', id, 0); f.native('onTime', id, 1)
  f.requests.at(-1).reject(new Error('temporary')); await flush()
  f.native('onTime', id, 2); assert.equal(f.requests.length, 2)
  assert.equal(f.events.some(e => e.name === 'error'), false)
  f.native('onEnded', id); assert.equal(f.requests.length, 3)
  assert.equal(f.requests.at(-1).query.data.segmentIndex, 1)
})

test('手动暂停后到达的旧播放回调不能重新播放', async t => {
  const f = fixture(t); await f.deliver(); const id = f.owner.data.slots[0].id
  f.native('onMetadata', id); f.owner.pause(); f.native('onPlay', id)
  assert.deepEqual(f.commands.at(-1), [id, 'pause'])
  assert.equal(f.events.some(e => e.name === 'play'), false)
})

test('首个定位等待期间换视频，旧请求的失败不影响新的视频', async t => {
  const f = fixture(t); const first = f.requests[0]
  f.owner.seek(12); f.timer(f.config.VIDEO_SEEK_PLAY_DELAY_MS)
  const oldSeek = f.requests[1]
  f.owner.properties.videoId = 'new'; f.owner.changeSource()
  first.reject(new Error('old first clip')); oldSeek.reject(new Error('old seek')); await f.deliver()
  assert.equal(f.events.some(e => e.name === 'error'), false)
  assert.equal(f.owner.data.slots.length, 1); assert.equal(f.owner.data.slots[0].initial, 0)
})

test('播放到边界时复用正在预取的分片，晚到结果只挂载一次', async t => {
  const f = fixture(t)
  await f.deliver()
  const first = f.owner.data.slots[0].id
  f.native('onMetadata', first)
  f.native('onTime', first, 1)
  assert.equal(f.requests.length, 2)
  f.native('onEnded', first)
  assert.equal(f.requests.length, 2)
  await f.deliver(f.requests[1])
  const next = f.owner.data.slots.at(-1).id
  f.native('onMetadata', next)
  assert.notEqual(next, first)
  assert.equal(f.owner.data.current, next)
  assert.equal(f.files.size, 2)
  assert.equal(f.requests.length, 2)
})
