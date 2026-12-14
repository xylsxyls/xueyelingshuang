'use strict'
const api = require('../../utils/api')
const gateway = require('../../utils/cookGateway')

Component({
  properties: { floating: { type: Boolean, value: false } },
  data: { label: '网络状态待核验', details: '', expanded: false },
  lifetimes: {
    attached() { this._alive = true; this._visible = true; this._epoch = 0; this.refresh() },
    detached() { this._alive = false; this._visible = false; ++this._epoch; clearTimeout(this._timer) }
  },
  pageLifetimes: {
    show() { this._visible = true; this.refresh() },
    hide() { this._visible = false; ++this._epoch; clearTimeout(this._timer) }
  },
  methods: {
    toggle() { this.setData({ expanded: !this.data.expanded }) },
    async refresh() {
      clearTimeout(this._timer)
      if (!this._alive || !this._visible || this._pending) return
      this._pending = true
      const epoch = this._epoch
      try {
        const state = gateway.snapshot()
        if (!state.connected) {
          this.setData({ label: state.recovering ? '网络连接恢复中…' : '登录后显示网络状态', details: '' })
          return
        }
        const marker = state.sessionMarker
        const result = await api.getNetworkStats({ isStale: () => !this._alive || !this._visible || epoch !== this._epoch || gateway.snapshot().sessionMarker !== marker })
        if (!this._alive || !this._visible || epoch !== this._epoch || gateway.snapshot().sessionMarker !== marker) return
        if (!result.ok) throw new Error('媒体诊断暂不可用')
        const rate = Math.max(0, Number(result.mediaKbps) || 0) / 1000
        const capacity = Math.max(0, Number(result.capacityKbps) || 0) / 1000
        const timing = getApp().globalData.networkTiming
        const suffix = timing ? ` · 最近接口 ${timing.totalMs}ms` : ''
        const stages = []
        if (timing) {
          stages.push(`客户端排队 ${timing.localQueueMs}ms`)
          if (timing.serverAdmissionMs != null && timing.serverDispatchMs != null) {
            stages.push(`接入及核验 ${timing.serverAdmissionMs}ms`, `工作线程排队 ${timing.serverDispatchMs}ms`)
          } else if (timing.queueMs != null) stages.push(`核验及排队 ${timing.queueMs}ms`)
          if (timing.workMs != null) stages.push(`业务 ${timing.workMs}ms`)
          stages.push(`总计 ${timing.totalMs}ms`)
        }
        const phase = timing ? `${timing.route}（${Math.max(0, Math.floor((Date.now() - timing.sampledAt) / 1000))}秒前），${stages.join('，')}。` : ''
        this.setData({ label: `媒体出口 ${rate.toFixed(2)} Mbps${capacity ? ' / ' + capacity + ' Mbps' : ''}${suffix}`,
          details: `约1秒采样，${result.connections || 0}个媒体连接。仅统计此HTTP进程已发送字节，不含网关、协议开销及其他程序；右侧容量来自服务器配置。${phase}` })
      } catch (error) {
        if (this._alive && this._visible && epoch === this._epoch && !api.isStaleError(error)) this.setData({ label: '网络诊断暂不可用，稍后重试', details: error.message || '' })
      } finally {
        this._pending = false
        if (this._alive && this._visible) this._timer = setTimeout(() => this.refresh(), 4000)
      }
    }
  }
})
