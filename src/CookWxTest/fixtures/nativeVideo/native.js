Page({
  data: { path: '', target: 0 },
  onLoad(query) {
    wx.__cookNativeProbe = []
    this.setData({ path: decodeURIComponent(query.file), target: Number(query.target) })
  },
  onReady() {
    this.context = wx.createVideoContext('nativeProbe')
    this.context.play()
  },
  onEvent(event) {
    const events = wx.__cookNativeProbe
    events.push({ type: event.type, detail: event.detail, at: Date.now() })
    if (events.length > 100) events.shift()
    if (event.type === 'loadedmetadata') this.context.seek(this.data.target)
  },
  onUnload() { if (this.context) this.context.pause() }
})