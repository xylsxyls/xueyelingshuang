const api = require('../../utils/api')
const gateway = require('../../utils/cookGateway')
const { errorText } = require('../../utils/accountErrors')
const A = require('../../cache/AccountProtocol')

Page({
  data: {
    userCategory: 'invalid', userCategoryText: '非法用户', vipLevel: 0, remainingText: '',
    mathEnabled: false, channelsLoaded: false, busy: false, order: null, orderText: '', answer: '', error: ''
  },
  onLoad() { this.visibility = 0 },
  onShow() {
    this.alive = true
    const visibility = ++this.visibility
    if (this.unsubscribe) this.unsubscribe()
    this.unsubscribe = gateway.subscribe(state => {
      if (!this.alive) return
      const seconds = Math.max(0, Number(state.vipRemainingSeconds) || 0)
      this.setData({ userCategory: state.userCategory, userCategoryText: state.userCategoryText,
        vipLevel: state.userCategory === 'vip' ? state.vipLevel : 0,
        remainingText: seconds ? Math.floor(seconds / 60) + '分' + seconds % 60 + '秒' : '' })
      if (!state.connected) this.setData({ order: null, answer: '' })
    })
    const reload = () => {
      if (!this.alive || visibility !== this.visibility) return
      this.setData({ busy: false })
      this.reload()
    }
    if (this.pending) this.pending.then(reload)
    else reload()
  },
  leave() {
    this.alive = false
    ++this.visibility
    if (this.unsubscribe) this.unsubscribe()
    this.unsubscribe = null
    this.setData({ answer: '' })
  },
  onHide() { this.leave() },
  onUnload() { this.leave() },
  showOrder(order) {
    const names = { [A.ACCOUNT_ORDER_PENDING]: '等待答题', [A.ACCOUNT_ORDER_FULFILLED]: '已完成',
      [A.ACCOUNT_ORDER_CANCELLED]: '已取消', [A.ACCOUNT_ORDER_EXPIRED]: '题目已过期', [A.ACCOUNT_ORDER_EXHAUSTED]: '尝试次数已用完' }
    this.setData({ order, orderText: order ? names[order.state] || '' : '', answer: '' })
  },
  run(action) {
    if (!this.alive || this.data.busy) return Promise.resolve()
    const visibility = this.visibility
    const marker = gateway.scopeMarker()
    const owner = gateway.snapshot().userId || marker.slice(0, marker.lastIndexOf(':'))
    const active = () => this.alive && visibility === this.visibility && gateway.snapshot().userId === owner
    this.setData({ busy: true, error: '' })
    const pending = (async () => {
      try {
        const result = await action()
        if (!active()) return
        if (result && Object.prototype.hasOwnProperty.call(result, 'math')) {
          this.setData({ mathEnabled: !!result.math, channelsLoaded: true })
          this.showOrder(result.order)
        } else this.showOrder(result)
      } catch (error) {
        if (!active()) return
        const order = await api.getVipOrder().catch(() => null)
        if (!active()) return
        this.showOrder(order)
        this.setData({ error: errorText(error) })
      } finally {
        if (this.pending === pending) this.pending = null
        if (this.alive && visibility === this.visibility) this.setData({ busy: false })
      }
    })()
    this.pending = pending
    return pending
  },
  reload() { return this.run(() => api.getVipStatus()) },
  createOrder() { return this.run(() => api.createVipOrder()) },
  queryOrder() { return this.run(() => api.queryVipOrder()) },
  refreshQuestion() { return this.run(() => api.refreshVipQuestion()) },
  cancelOrder() { return this.run(() => api.cancelVipOrder()) },
  submitAnswer() { const answer = this.data.answer.trim(); return this.run(() => api.answerVipQuestion(answer)) },
  onAnswer(e) { if (!this.data.busy) this.setData({ answer: e.detail.value }) },
  login() { wx.navigateTo({ url: '/pages/auth/login/login' }) }
})