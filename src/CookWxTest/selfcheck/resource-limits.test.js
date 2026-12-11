'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const { append } = require('../../CookWx/utils/feedWindow')
const { createRuntimeLoader } = require('../../CookWx/utils/gatewayRuntime')
const { createClock } = require('../../CookWx/utils/gatewayPlatform')
const { scheduleGateway } = require('../../CookWx/utils/gatewayPump')
const root = path.resolve(__dirname, '../../CookWx')
const flush = () => new Promise(resolve => setImmediate(resolve))

test('网关空闲降低轮询，连接与请求及时推进，提交唤醒空闲定时器', () => {
  const timers = new Map()
  let sequence = 0
  const next = () => {
    assert.equal(timers.size, 1)
    const [id, timer] = timers.entries().next().value
    timers.delete(id)
    timer.callback()
    return timer.delay
  }
  const client = scheduleGateway({ released: false, started: false, disposed: false, connectPromise: {},
    callbacks: new Map(), timer: null, pump() { if (!this.released) this.schedulePump() } },
  { setTimer: (callback, delay) => { const id = ++sequence; timers.set(id, { callback, delay }); return id }, clearTimer: id => timers.delete(id) })
  client.schedulePump()
  assert.equal(next(), 5)
  client.started = true; client.connectPromise = null
  assert.equal(next(), 5)
  assert.equal(next(), 100)
  client.callbacks.set(1n, {})
  client.schedulePump()
  client.schedulePump()
  assert.equal(next(), 5)
  client.callbacks.clear()
  assert.equal(next(), 5)
  assert.equal(next(), 100)
  client.disposed = true; client.schedulePump()
  assert.equal(next(), 5)
  client.released = true
  assert.equal(next(), 5)
  assert.equal(timers.size, 0)
  client.schedulePump()
  assert.equal(timers.size, 0)
  assert.equal(client.pumpSnapshot().scheduledDelayMs, 0)
})

test('网关文件流有在途工作时保持快速轮询，不把缩略图传输当空闲', () => {
  let activeFiles = 1, pending, delay
  const client = scheduleGateway({ released: false, started: true, disposed: false, connectPromise: null,
    callbacks: new Map(), timer: null, pump() { this.schedulePump() } },
  { hasWork: () => activeFiles > 0, setTimer(callback, milliseconds) { pending = callback; delay = milliseconds; return 1 }, clearTimer() {} })
  client.schedulePump(); pending()
  assert.equal(delay, 5)
  activeFiles = 0; pending()
  assert.equal(delay, 100)
})

test('高频Wasm轮询不反复调用微信计时桥，仍给出单调毫秒时间', () => {
  let calls = 0, wall = 1700000000000
  const clock = createClock(() => { calls++; return 123456.5 }, () => wall)
  for (let index = 0; index < 500000; index++) {
    if (index % 1000 === 0) wall++
    assert.equal(clock.now(), Math.floor(index / 1000) + 1)
  }
  assert.equal(calls, 1)
})

test('系统时间前跳、后跳及挂起由原始单调源校准，不延长身份期限', () => {
  let reference = 100000, wall = 1700000000000
  const clock = createClock(() => reference, () => wall)
  wall += 10; reference += 10; assert.equal(clock.now(), 10)
  wall += 3600000; reference += 20; assert.equal(clock.now(), 30)
  wall -= 7200000; reference += 10; assert.equal(clock.now(), 40)
  wall += 5000; reference += 5000; assert.equal(clock.now(), 5040)
  assert.equal(clock.snapshot().nativeReads, 4)
  reference -= 100; wall -= 1
  assert.throws(() => clock.now(), /计时器发生异常/)
})

test('首页裁剪历史时保留正在播放和定位的当前菜，忽略原生旧编号回调', async () => {
  let definition
  const config = { VIDEO_FEED_MAX_ITEMS: 24, VIDEO_FEED_HISTORY_ITEMS: 8 }
  vm.runInNewContext(fs.readFileSync(path.join(root, 'pages/home/home.js'), 'utf8'), {
    Page: value => { definition = value },
    require: name => name.endsWith('/api') ? { getFeed: async () => ({ ok: true, feed: Array.from({ length: 5 }, (_, id) => ({ videoId: 'next' + id })) }) }
      : name.endsWith('/config') ? config : name.endsWith('/feedWindow') ? { append }
        : name.endsWith('/videoPresentation') ? { fromServer: () => ({}) } : { info() {}, warn() {} }
  })
  const original = Array.from({ length: 24 }, (_, id) => ({ videoId: 'v' + id, feedKey: 'key' + id }))
  const page = { ...definition, data: { ...definition.data, feed: original, currentIndex: 23,
    videoCurrentSeconds: 17, videoDurationSeconds: 60 }, pageActive: true, loadRequestId: 1,
    pendingSeek: { index: 23, videoId: 'v23', seekSeconds: 17 }, logUserAction() {},
    setData(value, done) { Object.assign(this.data, value); if (done) done() }, prefetchPosterImages() {},
    clearPosterPrefetchRequests() {}, activateCurrentVideoSource(index, done) { if (done) done() }, syncVideoPlayback() {},
    scheduleMarkCurrentWatched() {}, ensureFeedAhead() {} }
  page.loadMoreFeed(); await flush()
  assert.equal(page.data.feed[page.data.currentIndex], original[23])
  assert.equal(page.pendingSeek.index, page.data.currentIndex)
  assert.equal(page.data.videoCurrentSeconds, 17)
  const current = page.data.currentIndex
  page.onSwiperChange({ detail: { current: 23, source: '' } })
  page.onSwiperAnimationFinish({ detail: { current: 23 } })
  assert.equal(page.data.currentIndex, current)
  page.onSwiperChange({ detail: { current: current + 1, source: 'touch' } })
  assert.equal(page.data.feed[page.data.currentIndex].videoId, 'next0')
})

test('连续浏览五千条视频时元数据有界，裁剪保留当前条和其后顺序', () => {
  let feed = [], index = 0, serial = 0, rebases = 0
  const batch = () => Array.from({ length: 5 }, () => ({ videoId: 'v' + serial++ }))
  feed = batch()
  for (let viewed = 0; viewed < 5000; viewed++) {
    if (feed.length - index < 4) {
      const current = feed[index]
      const next = feed[index + 1]
      const result = append(feed, batch(), index)
      assert.equal(result.feed[result.currentIndex], current)
      if (next) assert.equal(result.feed[result.currentIndex + 1], next)
      assert.ok(result.feed.length <= 24)
      feed = result.feed; index = result.currentIndex
      if (result.dropped) rebases++
    }
    index++
  }
  assert.ok(rebases > 100)
})

test('进度拖动暂不重新编号，单次最多额外保留一批，结束后收敛', () => {
  const feed = Array.from({ length: 24 }, (_, id) => ({ id }))
  const deferred = append(feed, Array.from({ length: 1000 }, () => ({})), 23, 24, 8, true)
  assert.equal(deferred.dropped, 0)
  assert.equal(deferred.currentIndex, 23)
  assert.equal(deferred.feed.length, 30)
  const compact = append(deferred.feed, [], deferred.currentIndex)
  assert.ok(compact.feed.length <= 24)
  assert.equal(compact.feed[compact.currentIndex], feed[23])
})

test('重复并发调用仅初始化一对Wasm，Account失败后不再分配第二个网络堆', async () => {
  let peers = 0, accounts = 0
  const loader = createRuntimeLoader(async () => { peers++; return { module: { HEAPU8: new Uint8Array(16) }, clients: 1, hosts: new Map() } },
    async () => { accounts++; throw new Error('Account init failed') })
  const results = await Promise.allSettled(Array.from({ length: 20 }, () => loader.load()))
  assert.ok(results.every(item => item.status === 'rejected'))
  await assert.rejects(loader.load(), /Account init failed/)
  assert.equal(peers, 1); assert.equal(accounts, 1)
  assert.equal(loader.snapshot().networkHeapBytes, 16)
  assert.equal(loader.snapshot().accountInstances, 0)
})

test('成功初始化长期复用，诊断只读当前堆大小，不再次创建或复制堆', async () => {
  let peers = 0, accounts = 0
  const network = { module: { HEAPU8: new Uint8Array(16) }, clients: 1, hosts: new Map([[1, {}]]) }
  const account = { module: { HEAPU8: new Uint8Array(4) } }
  const loader = createRuntimeLoader(async () => { peers++; return network }, async () => { accounts++; return account })
  const a = await loader.load(), b = await loader.load()
  assert.equal(a.runtime, b.runtime); assert.equal(a.accountRuntime, b.accountRuntime)
  assert.equal(peers, 1); assert.equal(accounts, 1)
  network.module.HEAPU8 = new Uint8Array(32)
  assert.equal(loader.snapshot().networkHeapBytes, 32)
})

test('登录作为启动页，组件只在实际使用页面登记，不提前装入全部步骤界面', () => {
  const app = JSON.parse(fs.readFileSync(path.join(root, 'app.json'), 'utf8'))
  assert.equal(app.pages[0], 'pages/auth/login/login')
  assert.equal(app.usingComponents, undefined)
  const routes = app.pages.concat((app.subPackages || []).flatMap(pkg =>
    pkg.pages.map(page => pkg.root + '/' + page)))
  const pageFiles = directory => fs.readdirSync(directory, { withFileTypes: true }).flatMap(entry => {
    const file = path.join(directory, entry.name)
    if (entry.isDirectory()) return pageFiles(file)
    return entry.name.endsWith('.wxml') ? [path.relative(root, file).replace(/\\/g, '/').slice(0, -5)] : []
  })
  assert.deepEqual([...routes].sort(), pageFiles(path.join(root, 'pages')).sort())
  for (const tab of app.tabBar.list) assert.ok(app.pages.includes(tab.pagePath), tab.pagePath)
  for (const route of routes) {
    const wxml = fs.readFileSync(path.join(root, route + '.wxml'), 'utf8')
    const json = JSON.parse(fs.readFileSync(path.join(root, route + '.json'), 'utf8'))
    for (const name of ['gateway-image', 'step-settings']) {
      if (wxml.includes('<' + name)) assert.ok(json.usingComponents[name], route + ': ' + name)
    }
  }
  const login = JSON.parse(fs.readFileSync(path.join(root, 'pages/auth/login/login.json'), 'utf8'))
  assert.equal(login.usingComponents && login.usingComponents['step-settings'], undefined)
  assert.doesNotMatch(fs.readFileSync(path.join(root, 'components/step-settings/step-settings.wxss'), 'utf8'), /\s(?:input|label|checkbox)[\s{]/)
})

test('首页只在当前位置附近创建媒体卡，隐藏页面移除整个媒体视图', () => {
  const wxml = fs.readFileSync(path.join(root, 'pages/home/home.wxml'), 'utf8')
  assert.match(wxml, /class="feed-card" wx:if="\{\{pageVisible && index >= currentIndex - 1 && index <= currentIndex \+ 1\}\}"/)
  let definition
  vm.runInNewContext(fs.readFileSync(path.join(root, 'pages/home/home.js'), 'utf8'), {
    Page: value => { definition = value }, require: name => name.endsWith('pageRecovery') ? { stop() {} } : {},
    wx: {}, getApp: () => ({})
  })
  const writes = []
  const page = { ...definition, data: { currentIndex: 0, feed: [], videoCurrentSeconds: 0 },
    setData: value => writes.push(value), logUserAction() {}, clearPosterPrefetchRequests() {}, clearWatchTimer() {}, pauseAllVideos() {} }
  page.onHide(); assert.equal(writes[0].pageVisible, false)
  writes.length = 0
  page.onUnload(); assert.equal(writes.length, 0)
})

test('懒加载图片离开视口释放解码源，页面隐藏废弃晚到结果，返回复用文件缓存', async () => {
  let definition, observe, release, fileDownloads = 0
  let cached = false
  const module = { exports: {} }
  vm.runInNewContext(fs.readFileSync(path.join(root, 'components/gateway-image/gateway-image.js'), 'utf8'), {
    module, Component: value => { definition = value }, require: name => name.endsWith('/config') ? { NETWORK_TRANSPORT: 'gateway' }
      : name.endsWith('/cookGateway') ? { subscribe: () => () => {}, snapshot: () => ({ connected: true, userId: 'u' }) }
        : { isGatewayMedia: () => true, acquire() {
          if (cached) return Promise.resolve({ path: '/cached/image.jpg', release() {} })
          fileDownloads++; return new Promise(resolve => { release = () => { cached = true; resolve({ path: '/cached/image.jpg', release() {} }) } })
        } }
  })
  const owner = { ...definition.methods, properties: { src: '/api/videos/poster?videoId=v', lazyLoad: true }, data: {},
    setData(value) { Object.assign(this.data, value) }, createIntersectionObserver: () => ({
      relativeToViewport() { return this }, observe(selector, fn) { observe = fn }, disconnect() {} }) }
  definition.lifetimes.attached.call(owner); definition.lifetimes.ready.call(owner)
  observe({ intersectionRatio: 1 }); assert.equal(fileDownloads, 1)
  definition.pageLifetimes.hide.call(owner); release(); await flush()
  assert.equal(owner.data.resolvedSource, '')
  definition.pageLifetimes.show.call(owner); observe({ intersectionRatio: 1 }); await flush()
  assert.equal(owner.data.resolvedSource, '/cached/image.jpg')
  observe({ intersectionRatio: 0 }); assert.equal(owner.data.resolvedSource, '')
  observe({ intersectionRatio: 1 }); await flush()
  assert.equal(owner.data.resolvedSource, '/cached/image.jpg'); assert.equal(fileDownloads, 1)
  definition.lifetimes.detached.call(owner)
})

test('全局异常保留调用栈和路由并脱敏，不重复记录、不吞掉原生控制台', () => {
  const logs = []; let onError, onRejection
  const module = { exports: {} }
  vm.runInNewContext(fs.readFileSync(path.join(root, 'utils/runtimeErrors.js'), 'utf8'), {
    module, getCurrentPages: () => [{ route: 'pages/auth/login/login' }],
    require: () => ({ error: (...args) => logs.push(args), flush() {} })
  })
  const errors = module.exports
  const platform = { onError(fn) { onError = fn }, onUnhandledRejection(fn) { onRejection = fn } }
  errors.install(platform); errors.install(platform)
  onError('Error: failed "password":"private-value"\n at app.js:20')
  errors.onAppError('same error')
  onRejection({ reason: { stack: 'Error token=private-token\n at api.js:10' } })
  assert.equal(logs.length, 2)
  assert.equal(logs[0][2].route, 'pages/auth/login/login')
  assert.match(logs[0][2].error, /app.js:20/)
  assert.doesNotMatch(JSON.stringify(logs), /private-value|private-token/)
})

test('异常采集遇到早期路由或存储故障不能再次抛错', () => {
  const module = { exports: {} }
  vm.runInNewContext(fs.readFileSync(path.join(root, 'utils/runtimeErrors.js'), 'utf8'), {
    module, getCurrentPages() { throw new Error('route not ready') },
    require: () => ({ error() { throw new Error('storage unavailable') }, flush() {} })
  })
  assert.doesNotThrow(() => module.exports.onAppError('original error'))
})
