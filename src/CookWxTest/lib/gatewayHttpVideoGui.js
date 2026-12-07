'use strict'
const assert = require('node:assert/strict')
const { until } = require('./wait')

// Observe actual WeChat native clock events, never simulate decoded frames.
async function checkHttpVideoGui(simulator, reporter) {
  const mini = simulator.mini
  await simulator.page('/pages/home/home', true)
  const read = () => mini.evaluate(() => {
    const page = getCurrentPages().slice(-1)[0]
    const player = page.selectComponent('#feedPlayer' + page.data.currentIndex)
    return { current: page.data.videoCurrentSeconds, duration: page.data.videoDurationSeconds,
      source: player && player.data.source, status: player && player.data.status,
      events: (wx.__cookNativeEvents || []).slice(-4), seeks: (wx.__cookTestSeeks || []).slice(-8) }
  })
  await until(async () => {
    const value = await read(); reporter.report.httpVideoLast = value
    return value.current > .3 && value.duration > 0 && /^http:\/\/127\.0\.0\.1:/.test(value.source || '')
  }, 'official native HTTP video advances', 30000)
  const seeks = []
  for (const fraction of [.6, .15, .4]) {
    const began = await mini.evaluate(part => {
      const page = getCurrentPages().slice(-1)[0]
      const event = { currentTarget: { dataset: { index: page.data.currentIndex } }, detail: { value: part * 1000 } }
      const time = Date.now(), target = page.data.videoDurationSeconds * part
      page.onProgressChanging(event); page.onProgressChange(event)
      return { time, target }
    }, fraction)
    const result = await until(async () => {
      const value = await read(); reporter.report.httpVideoLast = value
      const found = value.seeks.find(item => item.at >= began.time && Math.abs(item.requested - began.target) < .01)
      return found && found
    }, 'actual native HTTP seek confirmation', 15000)
    seeks.push({ target: began.target, actual: result.actual, milliseconds: result.at - began.time })
  }
  const final = await read()
  const source = final.source, position = final.current
  await until(async () => {
    const value = await read(); reporter.report.httpVideoLast = value
    assert.equal(value.source, source, 'continuous playback unexpectedly replaced HTTP source')
    return value.current > position + 3
  }, 'native HTTP playback remains continuous', 10000)
  await simulator.page('/pages/mine/mine', true)
  await until(() => mini.evaluate(() => getCurrentPages().slice(-1)[0].data.userCategory === 'normal'),
    'My page remains authenticated after native HTTP video', 15000)
  reporter.report.cases.push({ name: 'official WeChat HTTP native playback, three seeks, continuous clock and My-page identity', pass: true, seeks })
  reporter.save()
}
module.exports = { checkHttpVideoGui }
