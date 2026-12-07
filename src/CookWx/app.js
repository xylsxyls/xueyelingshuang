const runtimeErrors = require('./utils/runtimeErrors')
runtimeErrors.install(typeof wx === 'undefined' ? null : wx)
const api = require('./utils/api')
const voice = require('./utils/voice')
const config = require('./utils/config')

App({
  onError: runtimeErrors.onAppError,
  onUnhandledRejection: runtimeErrors.onAppRejection,
  resourceSnapshot() {
    const pages = typeof getCurrentPages === 'function' ? getCurrentPages() : []
    return { network: require('./utils/cookGateway').resourceSnapshot(),
      pages: pages.map(page => {
        const components = typeof page.selectAllComponents === 'function' ? page.selectAllComponents('.feed-video') : []
        return { route: page.route, feedItems: (page.data.feed || []).length,
          players: components.filter(item => item.resourceSnapshot).map(item => item.resourceSnapshot()) }
      }) }
  },
  globalData: {
    userId: '',
    account: null,
    token: '',
    userCategory: 'invalid',
    userCategoryText: '未登录',
    clientType: 'wechat_mini',
    clientVersion: '0.2.0',
    selectedRecipeIds: [],
    selectedRecipes: [],
    lastPreview: null,
    lastPreviewRecipeKey: '',
    lastPreviewNeedsTimeBlocks: false,
    lastPlan: null,
    voiceGender: 'female',
    currentCookVoiceGender: '',
    pendingCookVoiceTexts: [],
    pendingCookSyncReports: [],
    mineInitialTab: '',
    messageInitialTab: '',
    messageTargetUserId: '',
    followStateChanges: {},
    socialStateVersion: 0
  },

  onLaunch() {
    if (typeof wx.onMemoryWarning === 'function') wx.onMemoryWarning(event => {
      const pages = typeof getCurrentPages === 'function' ? getCurrentPages() : []
      pages.forEach(page => { if (page.onMemoryPressure) page.onMemoryPressure() })
      require('./utils/debugLog').warn('MEMORY', 'PRESSURE', { level: event.level, resources: this.resourceSnapshot() })
    })
    if (config.NETWORK_TRANSPORT === 'gateway') {
      // 缓存不构成身份。Wasm凭据只存在当前应用生命周期中，冷启动需要重新登录。
      wx.removeStorageSync(api.TOKEN_KEY)
      wx.removeStorageSync(api.ACCOUNT_KEY)
      this.globalData.voiceGender = wx.getStorageSync(voice.STORAGE_KEY) || 'female'
      if (wx.onNetworkStatusChange) wx.onNetworkStatusChange(result => {
        require('./utils/cookGateway').setNetworkAvailable(result.isConnected)
      })
      return
    }
    const token = wx.getStorageSync(api.TOKEN_KEY) || ''
    const account = wx.getStorageSync(api.ACCOUNT_KEY) || null
    const voiceGender = wx.getStorageSync(voice.STORAGE_KEY) || 'female'
    this.globalData.token = token
    this.globalData.account = account
    this.globalData.userId = account && account.userId ? account.userId : ''
    this.globalData.voiceGender = voiceGender
    if (!token) {
      return
    }
    api.session()
      .then((res) => {
        if (res.ok && res.account) {
          this.globalData.account = res.account
          this.globalData.userId = res.account.userId || ''
          wx.setStorageSync(api.ACCOUNT_KEY, res.account)
        }
      })
      .catch(() => {})
  },

  onHide() {
    require('./utils/debugLog').flush()
    require('./utils/httpMediaCache').maintain()
    if (config.NETWORK_TRANSPORT === 'gateway') {
      const gateway = require('./utils/cookGateway')
      gateway.setForeground(false)
      clearTimeout(this.backgroundDisconnect)
      this.backgroundDisconnect = setTimeout(() => {
        this.backgroundDisconnect = null
        gateway.disconnect()
      }, config.GATEWAY_BACKGROUND_GRACE_MS)
    }
  },

  onShow() {
    require('./utils/httpMediaCache').maintain()
    if (config.NETWORK_TRANSPORT !== 'gateway') return
    clearTimeout(this.backgroundDisconnect)
    this.backgroundDisconnect = null
    const gateway = require('./utils/cookGateway')
    if (gateway.resume) gateway.resume()
    if (gateway.canRestoreSession() && !gateway.hasSession()) {
      return gateway.getClient().then(client => client.request({ url: '/api/auth/session' }))
        .then(res => { if (res.statusCode !== 200) throw new Error('会话已失效') })
        .catch(error => {
          if (error.code === 'COOK_GATEWAY_STALE') return
          // A temporary connection/Account outage leaves only a retryable
          // in-memory credential, never an offline normal/VIP identity.
          if (!gateway.canRestoreSession()) {
            api.clearSession()
            wx.reLaunch({ url: '/pages/auth/login/login' })
          }
        })
    }
  }
})