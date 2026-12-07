const api = require('../../../utils/api')
const A = require('../../../cache/AccountProtocol')
const { errorText } = require('../../../utils/accountErrors')

Page({
  data: {
    mode: 'login', account: '', password: '', nickname: '', phone: '', code: '',
    newPassword: '', confirmPassword: '', passwordVerified: false, challenge: '',
    userCategory: 'invalid', userCategoryText: '非法用户', phoneDisplay: '未绑定',
    passwordChangeRequired: false, loginError: '', submitting: false, sending: false,
    channels: { sms: false, wechat: false, qq: false }, channelsLoaded: false
  },
  onLoad(options) {
    this.visibility = 0
    this.operation = 0
    if (options && options.mode === 'security') this.setData({ mode: 'security' })
  },
  onShow() {
    this.alive = true
    const visibility = ++this.visibility
    const operation = this.operation
    this.setData({ submitting: false, sending: false, channelsLoaded: false })
    this.unsubscribeCategory = require('../../../utils/cookGateway').subscribe(state => {
      if (this.alive) this.setData({ userCategory: state.userCategory, userCategoryText: state.userCategoryText,
        phoneDisplay: state.phoneDisplay || '未绑定', passwordChangeRequired: !!state.passwordChangeRequired })
    })
    api.accountChannels().then(channels => {
      if (this.alive && visibility === this.visibility) this.setData({ channels, channelsLoaded: true })
    }).catch(error => {
      if (this.alive && visibility === this.visibility) {
        const changes = { channelsLoaded: true }
        // A session-changing action can supersede this read-only channel query.
        // Its late cancellation must not overwrite the active login result.
        if (operation === this.operation && error.accountResult !== A.ACCOUNT_CANCELLED && error.code !== 'COOK_GATEWAY_STALE')
          changes.loginError = this.errorText(error)
        this.setData(changes)
      }
    })
  },
  leave(unloading = false) {
    this.alive = false
    ++this.visibility
    ++this.operation
    if (this.unsubscribeCategory) this.unsubscribeCategory()
    this.unsubscribeCategory = null
    const cleared = { password: '', code: '', newPassword: '', confirmPassword: '', passwordVerified: false, challenge: '' }
    if (unloading) Object.assign(this.data, cleared)
    else this.setData(cleared)
  },
  onHide() { this.leave() },
  onUnload() { this.leave(true) },
  errorText(error) {
    return errorText(error)
  },
  onInput(e) {
    if (this.data.submitting || this.data.sending) return
    const key = e.currentTarget.dataset.field
    if (['account', 'password', 'nickname', 'phone', 'code', 'newPassword', 'confirmPassword'].includes(key)) {
      const changes = { [key]: e.detail.value }
      if (key === 'phone') Object.assign(changes, { challenge: '', code: '', passwordVerified: false })
      this.setData(changes)
    }
  },
  setMode(e) {
    if (this.data.submitting || this.data.sending) return
    const mode = e.currentTarget.dataset.mode
    if (!['login', 'register', 'sms', 'bind', 'recover', 'security'].includes(mode)) return
    ++this.operation
    this.setData({ mode, loginError: '', password: '', code: '', newPassword: '', confirmPassword: '',
      challenge: '', passwordVerified: false })
  },
  async run(action, success, failure) {
    if (this.data.submitting || this.data.sending) return
    const operation = ++this.operation
    this.setData({ submitting: true, loginError: '' })
    try {
      const result = await action()
      if (result && result.ok === false) throw new Error(result.message || '操作失败')
      if (this.alive && operation === this.operation && success) await success(result)
    } catch (error) {
      if (this.alive && operation === this.operation) {
        const changes = { loginError: this.errorText(error) }
        if (this.data.mode === 'recover' && error.accountResult === 4)
          Object.assign(changes, { passwordVerified: false, challenge: '', code: '' })
        this.setData(changes)
        if (failure) failure(error)
      }
    } finally {
      if (this.alive && operation === this.operation) this.setData({ submitting: false, password: '', newPassword: '', confirmPassword: '' })
    }
  },
  loggedIn() { wx.switchTab({ url: '/pages/home/home' }) },
  submit() {
    const account = this.data.account.trim()
    const password = this.data.password
    if (!account || !password) return this.setData({ loginError: '请输入账号和密码' })
    if (this.data.mode === 'register' && password.length < 8) return this.setData({ loginError: '注册密码至少需要8个字符' })
    return this.run(() => this.data.mode === 'register'
      ? api.register(account, password, this.data.nickname.trim() || account) : api.login(account, password), () => this.loggedIn())
  },
  async sendCode() {
    if (this.data.sending || this.data.submitting) return
    if (!this.data.channels.sms) return this.setData({ loginError: '服务器尚未配置短信服务' })
    const phone = this.data.phone.trim()
    if (!/^1[3-9]\d{9}$/.test(phone)) return this.setData({ loginError: '请输入有效的手机号' })
    const purposes = { sms: A.ACCOUNT_SMS_LOGIN, bind: A.ACCOUNT_SMS_BIND_PHONE, recover: A.ACCOUNT_SMS_RESET_PASSWORD }
    const purpose = purposes[this.data.mode]
    if (!purpose) return
    const operation = ++this.operation
    this.setData({ sending: true, loginError: '', challenge: '', passwordVerified: false, code: '' })
    try {
      const result = await api.sendAccountSms(phone, purpose)
      if (this.alive && operation === this.operation) this.setData({ challenge: result.challenge })
    } catch (error) {
      if (this.alive && operation === this.operation) this.setData({ loginError: this.errorText(error) })
    } finally {
      if (this.alive && operation === this.operation) this.setData({ sending: false })
    }
  },
  submitCode() {
    const { mode, challenge, code } = this.data
    if (!challenge || !/^\d{6}$/.test(code)) return this.setData({ loginError: '请先获取并填写6位短信验证码' })
    if (mode === 'sms') return this.run(() => api.loginSms(challenge, code), () => this.loggedIn())
    if (mode === 'bind') return this.run(() => api.bindPhone(challenge, code), () => {
      this.setData({ mode: 'security', challenge: '', code: '' })
      wx.showToast({ title: '手机绑定成功', icon: 'success' })
    })
    if (mode === 'recover') return this.run(() => api.verifyPasswordSms(challenge, code), () => {
      this.setData({ passwordVerified: true, code: '', loginError: '' })
    })
  },
  savePassword() {
    if (!this.data.passwordVerified) return
    const password = this.data.newPassword
    if (password.length < 8) return this.setData({ loginError: '新密码至少需要8个字符' })
    if (password !== this.data.confirmPassword) return this.setData({ loginError: '两次新密码不一致' })
    return this.run(() => api.resetPassword(password), () => {
      this.setData({ mode: 'login', passwordVerified: false, challenge: '', code: '' })
      wx.showModal({ title: '密码已修改', content: '请使用新密码重新登录，原登录会话已失效。', showCancel: false })
    }, () => this.setData({ passwordVerified: false, challenge: '', code: '' }))
  },
  wechatLogin() {
    if (!this.data.channels.wechat) return this.setData({ loginError: '服务器尚未配置微信登录' })
    return this.run(async () => {
      const result = await new Promise((resolve, reject) => wx.login({ success: resolve, fail: reject }))
      if (!result.code) throw new Error('微信未返回有效的授权码')
      return api.loginExternal('wechat', result.code)
    }, () => this.loggedIn())
  }
})