'use strict'
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const presentation = require('../../CookWx/utils/menuPresentation')
const flush = () => new Promise(resolve => setImmediate(resolve))

function fixture(route, api = {}) {
  const root = path.resolve(__dirname, '../../CookWx'), cache = new Map(), patches = [], timers = []
  const app = { globalData: { userId: 'self', selectedRecipeIds: [] } }
  const wx = { showToast() {} }
  const context = { wx, getApp: () => app, console, clearTimeout() {}, clearInterval,
    setTimeout(callback) { timers.push(callback); return timers.length } }
  const load = file => {
    if (file === path.join(root, 'utils/cookGateway.js')) return { scopeMarker: () => 'self:session', snapshot: () => ({ connected: true, userId: 'self' }), subscribe: () => () => {} }
    const name = file.replace(/\\/g, '/')
    if (name.endsWith('utils/api.js')) return api
    if (name.endsWith('utils/debugLog.js')) return { info() {}, warn() {}, error() {} }
    if (cache.has(file)) return cache.get(file).exports
    const module = { exports: {} }; cache.set(file, module)
    vm.runInNewContext(fs.readFileSync(file, 'utf8'), { ...context, module, exports: module.exports,
      require: name => load(path.resolve(path.dirname(file), name) + '.js') }, { filename: file })
    return module.exports
  }
  let page
  const file = path.join(root, 'pages', route + '.js')
  vm.runInNewContext(fs.readFileSync(file, 'utf8'), { ...context, Page: value => { page = value },
    require: name => load(path.resolve(path.dirname(file), name) + '.js') }, { filename: file })
  page.data = JSON.parse(JSON.stringify(page.data)); page.pageActive = true
  page.setData = (patch, callback) => {
    patches.push(JSON.parse(JSON.stringify(patch)))
    Object.entries(patch).forEach(([key, value]) => {
      const fields = key.replace(/\[(\d+)\]/g, '.$1').split('.'); let target = page.data
      fields.slice(0, -1).forEach(field => { target = target[field] })
      target[fields.at(-1)] = value
    })
    if (callback) callback()
  }
  return { page, patches, timers }
}

test('970 菜单分组保持分类和菜品顺序、搜索匹配、空分类及选择状态', () => {
  const categories = ['荤菜', '蔬菜', '主食']
  const recipes = [{ id: 'a', title: '白菜', category: '蔬菜' }, { id: 'b', title: '青菜', category: '蔬菜' },
    { id: 'c', title: '炒肉', category: '荤菜', subtitle: '配白菜' }]
  const data = presentation.filter(recipes, categories, ' 白菜 ', { c: true })
  assert.deepEqual(data.filteredRecipes.map(row => row.id), ['a', 'c'])
  assert.deepEqual(data.menuSections.map(section => section.recipes.map(row => row.id)), [['c'], ['a'], []])
  assert.equal(data.menuSections[0].recipes[0].selected, true)
  assert.equal(recipes[2].selected, undefined, 'Filtering must not mutate authoritative source rows')
})

test('971 千条菜单选择只更新三个选中字段，不发送整表；取消与重复操作一致', () => {
  const { page, patches } = fixture('menu/menu')
  page.data.recipes = Array.from({ length: 1000 }, (_, index) => ({ id: 'r' + index, selected: false,
    category: '荤菜', title: '菜单' + index, subtitle: '说明'.repeat(100), tags: ['甲', '乙'] }))
  Object.assign(page.data, presentation.filter(page.data.recipes, ['荤菜'], '', {}))
  page.data.selectedMap = { r500: true }
  page.refreshRecipeSelectionState()
  assert.equal(Object.keys(patches[0]).length, 3)
  assert.ok(Buffer.byteLength(JSON.stringify(patches[0])) < 256)
  assert.equal(page.data.recipes[500].selected, true)
  assert.equal(page.data.filteredRecipes[500].selected, true)
  assert.equal(page.data.menuSections[0].recipes[500].selected, true)
  page.refreshRecipeSelectionState(); assert.equal(patches.length, 1)
  page.data.selectedMap = {}; page.refreshRecipeSelectionState()
  assert.equal(page.data.menuSections[0].recipes[500].selected, false)
})

test('972 同一轮重复布局请求只执行一次，隐藏前已提交的布局结果不能改页面', () => {
  const { page, timers } = fixture('menu/menu')
  let queries = 0, result
  page.createSelectorQuery = () => {
    queries++
    const query = { select() { return query }, selectAll() { return query }, boundingClientRect() { return query },
      scrollOffset() { return query }, exec(callback) { result = callback } }
    return query
  }
  for (let count = 0; count < 20; count++) page.measureSections()
  assert.equal(timers.length, 1); timers[0](); assert.equal(queries, 1)
  page.invalidatePageRequests()
  result([{ top: 0, bottom: 800 }, { scrollTop: 0 }, [], null, null, [], { top: 300 }])
  assert.equal(page.data.recipeBottomSpace, 24)
})

test('973 我的喜欢和头像资料就绪即展示，不等慢菜谱请求；后续整体结果保持一致', async () => {
  let completeRecipes
  const { page } = fixture('mine/mine', { getAccount: async () => ({ ok: true, account: { userId: 'self', coins: 42 }, profile: { introduction: '厨友' } }),
    getRecipes: () => new Promise(resolve => { completeRecipes = resolve }), getFeed: async () => ({ ok: true, feed: [{ videoId: 'v', title: '喜欢的视频' }] }) })
  page.data.activeAssetTab = 'liked'
  const pending = page.load(); await flush()
  assert.equal(page.data.account.coins, 42)
  assert.equal(page.data.assetItems.length, 1)
  assert.equal(page.data.assetItems[0].videoId, 'v')
  completeRecipes({ ok: true, recipes: [] }); await pending
  assert.equal(page.data.assetItems[0].videoId, 'v')
})

test('974 我的页面隐藏后，晚到喜欢和资料响应不更新列表', async () => {
  let completeFeed, completeRecipes
  const { page } = fixture('mine/mine', { getAccount: async () => ({ ok: true, account: { userId: 'self' } }),
    getRecipes: () => new Promise(resolve => { completeRecipes = resolve }), getFeed: () => new Promise(resolve => { completeFeed = resolve }) })
  page.data.activeAssetTab = 'liked'
  const pending = page.load(); page.onHide()
  completeFeed({ ok: true, feed: [{ videoId: 'old' }] }); completeRecipes({ ok: true, recipes: [] })
  await pending
  assert.equal(page.data.assetItems.length, 0)
})