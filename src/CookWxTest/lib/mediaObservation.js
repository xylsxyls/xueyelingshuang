// 只插入隔离副本，记录产品真实事件，不修改播放结果或就绪条件。
function instrumentPlayer(source) {
  if (source.includes("backend: 'local-segments'")) {
    const marker = "this.emit('seekcomplete',"
    if (!source.includes(marker)) throw new Error('本地分片定位观察入口改变')
    return source.replace(marker, `const observed = wx.__cookTestSeeks = wx.__cookTestSeeks || []
          observed.push({ requested, actual, at: Date.now() })
          if (observed.length > 64) observed.shift()
          ` + marker)
  }
  if (source.includes("backend: 'http-native'")) {
    const time = 'this._position = actual'
    const seek = "this.triggerEvent('seekcomplete',"
    if (!source.includes(time) || !source.includes(seek)) throw new Error('原生HTTP观察入口改变')
    // These are native playback clock events, not decoded Canvas frame counts.
    return source.replace(time, time + `
      const nativeEvents = wx.__cookNativeEvents = wx.__cookNativeEvents || []
      nativeEvents.push({ name: 'timeupdate', backend: 'http-native', at: Date.now(), position: actual, videoId: this.properties.videoId })
      if (nativeEvents.length > 2000) nativeEvents.shift()
    `).replace(seek, `const observations = wx.__cookTestSeeks = wx.__cookTestSeeks || []
      observations.push({ backend: 'http-native', videoId: this.properties.videoId, generation: this._generation, requested: this._requestedPosition, actual, at: Date.now() })
      if (observations.length > 2000) observations.shift()
      ` + seek)
  }
  const draw = 'if (this._renderer.draw(frame)) {'
  const preview = "this.triggerEvent('frame', { backend: 'local-preview' })"
  const seek = "this.triggerEvent('seekcomplete',"
  for (const marker of [draw, preview, seek]) {
    if (!source.includes(marker)) throw new Error('播放器观察入口改变，需更新测试观察桥')
  }
  const prefix = `function __cookObserveFrame(owner, backend) {
    wx.__cookTestFrameCount = (wx.__cookTestFrameCount || 0) + 1
    const frames = wx.__cookTestFrames = wx.__cookTestFrames || []
    frames.push({ backend, videoId: owner.properties.videoId, generation: owner._generation, position: owner.currentPosition(), at: Date.now() })
    if (frames.length > 2000) frames.shift()
  }
`
  return prefix + source
    .replace(draw, draw + " __cookObserveFrame(this, 'decoder');")
    .replace(preview, "__cookObserveFrame(this, 'local-preview'); " + preview)
    .replace(seek, `const observations = wx.__cookTestSeeks = wx.__cookTestSeeks || []
      observations.push({ backend: localPreview ? 'local-preview' : 'decoder', videoId: this.properties.videoId, generation: this._generation, requested: this._requestedPosition, actual: positionSeconds, at: Date.now() })
      if (observations.length > 2000) observations.shift()
      ` + seek)
}

module.exports = { instrumentPlayer }
