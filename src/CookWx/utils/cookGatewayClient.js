'use strict'

const { createServiceClient } = require('../network/NetWxClient')
const { NetInterfaceMessage } = require('../network/NetInterfaceMessage')
const { NetAccountClient } = require('../network/NetAccountClient')
const A = require('../cache/AccountProtocol')
const P = require('./cookGatewayProtocol')
const V = require('./cookGatewayValues')
const { CookGatewayFiles } = require('./cookGatewayFiles')
const { AccountVip } = require('./accountVip')

function invalidState() {
  return Object.freeze({ userCategory: 'invalid', userCategoryText: '未登录', userId: '',
    login: '', vipLevel: 0, vipUntil: 0, vipRemainingSeconds: 0, serverUtc: 0, connected: false, sessionMarker: '', phone: '', phoneDisplay: '未绑定',
    phoneBound: false, bindPhoneRequired: false, passwordChangeRequired: false })
}

function staleResult() {
  const error = new Error('旧连接结果已作废')
  error.code = 'COOK_GATEWAY_STALE'
  return error
}

// Account的C++状态是唯一身份来源。这里仅桥接Cook业务和页面展示。
class CookGatewayClient {
  constructor(options) {
    this.options = options
    this.runtime = options.runtime
    this.accountRuntime = options.accountRuntime
    this.product = options.product
    this.account = new NetAccountClient(this.accountRuntime, this.product)
    this.network = null
    this.connecting = null
    this.restoring = null
    this.connection = [0, 0]
    this.state = invalidState()
    this.onlineIdentity = null
    this.listeners = new Set()
    this.transportWaits = new Set()
    this.expiryTimer = null
    this.authenticating = false
    this.closed = false
    this.hasIdentity = false
    this.files = new CookGatewayFiles(this)
    this.vip = new AccountVip(this)
  }

  // Let pages leave an ended generation immediately. The SDK still owns and
  // drains every submitted operation, including its buffers and late replies.
  waitOnTransport(network, promise) {
    return new Promise((resolve, reject) => {
      const wait = { network, reject }
      this.transportWaits.add(wait)
      Promise.resolve(promise).then(value => {
        if (this.transportWaits.delete(wait)) resolve(value)
      }, error => {
        if (this.transportWaits.delete(wait)) reject(error)
      })
      if (network !== this.network && this.transportWaits.delete(wait)) reject(staleResult())
    })
  }
  endTransportWaits(network) {
    for (const wait of this.transportWaits) {
      if (wait.network !== network) continue
      this.transportWaits.delete(wait)
      wait.reject(staleResult())
    }
  }
  snapshot() { return this.state }
  clockNow() {
    try { return this.options.clock() }
    catch (error) { this.invalidate(error); throw error }
  }
  subscribe(callback) {
    this.listeners.add(callback)
    callback(this.state)
    return () => this.listeners.delete(callback)
  }

  publish(state) {
    const previous = this.state
    this.state = Object.freeze(state)
    // Proof timestamps change for every reply. Only meaningful identity changes need a UI update.
    const changed = Object.keys(state).some(key => key !== 'serverUtc' && key !== 'vipRemainingSeconds' && state[key] !== previous[key]) ||
      Object.keys(previous).some(key => !(key in state))
    if (!changed) return
    const deliver = callback => {
      try { callback(this.state) } catch (error) {
        if (this.options.onDiagnostic) this.options.onDiagnostic('STATE_LISTENER_FAILED', { reason: String(error.message || error).slice(0, 160) })
      }
    }
    if (this.options.onState) deliver(this.options.onState)
    this.listeners.forEach(deliver)
  }

  invalidate(error) {
    clearTimeout(this.expiryTimer)
    this.expiryTimer = null
    this.onlineIdentity = null
    const recovering = this.hasIdentity && !this.closed
    this.publish(Object.assign({}, invalidState(), { recovering,
      cacheOwner: recovering ? (this.lastSessionMarker || '').split(':')[0] : '',
      connectionStatus: recovering ? 'recovering' : 'unauthenticated',
      userCategoryText: recovering ? '连接恢复中' : '未登录' }))
    if (error && typeof this.options.onDiagnostic === 'function') this.options.onDiagnostic('IDENTITY_RECHECK', {
      code: error.code, accountResult: error.accountResult, reason: String(error.message || '').slice(0, 160) })
  }

  nextConnection() {
    if (this.connection[0] === 0xffffffff) {
      if (this.connection[1] === 0xffffffff) throw new Error('连接代次已耗尽')
      this.connection = [0, this.connection[1] + 1]
    } else this.connection = [this.connection[0] + 1, this.connection[1]]
    return this.connection.slice()
  }

  isCurrent(network, account, generation) {
    // The recovery coordinator survives TLS replacement. Its object identity
    // alone cannot distinguish an old completion from the current generation.
    return !this.closed && this.network === network && this.account === account &&
      network.ready && !network.disposed && this.connection[0] === generation[0] && this.connection[1] === generation[1] &&
      account.generation[0] === generation[0] && account.generation[1] === generation[1]
  }

  accountFailure(error) {
    // INVALID also denotes a malformed/mismatched protocol response. The SDK
    // retains its credential in that case; only an authoritative rejection
    // revokes the login. Online state still requires a new successful proof.
    if (error.accountResult === A.ACCOUNT_UNAUTHORIZED) this.forget()
    else if (error.accountResult === A.ACCOUNT_CLOCK_ERROR || error.accountResult === A.ACCOUNT_INVALID ||
        error.accountResult === A.ACCOUNT_STORAGE_FAILED || error.accountResult === A.ACCOUNT_UNAVAILABLE ||
        error.accountResult === A.ACCOUNT_VIP_REQUIRED) {
      // An ordinary operation may fail while the current proof is still good.
      // Query the Account SDK before changing the identity displayed by Cook.
      let message
      try {
        message = new NetInterfaceMessage(this.runtime)
        message.parse(this.account.copyState())
        if (V.integer(message, A.ACCOUNT_FIELD_AUTHENTICATED) !== 1 || V.integer(message, A.ACCOUNT_FIELD_CONNECTED) !== 1)
          this.invalidate(error)
        else if (error.accountResult === A.ACCOUNT_VIP_REQUIRED && this.onlineIdentity && this.state.vipLevel > 0) {
          this.onlineIdentity.vipLevel = this.onlineIdentity.vipUntil = 0
          this.publish(Object.assign({}, this.state, { vipLevel: 0, vipUntil: 0, vipRemainingSeconds: 0, userCategory: 'normal', userCategoryText: '普通用户' }))
        }
      } catch (_) { this.invalidate(error) }
      finally { if (message) message.dispose() }
    }
  }

  async ensureConnected() {
    if (this.closed) throw new Error('账号网络已关闭')
    if (this.connecting) return this.connecting
    if (this.network && !this.network.disposed) {
      const existing = this.network
      const pending = this.waitOnTransport(existing, existing.connect()).then(async () => {
        if (this.closed || this.network !== existing) throw new Error('旧连接已作废')
        if (this.restoring) await this.restoring
        return existing
      })
      this.connecting = pending
      try { return await pending } finally { if (this.connecting === pending) this.connecting = null }
    }
    let network
    let initialized = false
    const settings = Object.assign({}, this.options.transport, {
      runtime: this.runtime,
      serviceId: this.product,
      onReady: () => { initialized = true; this.activate(network) },
      onClose: error => {
        if (this.network !== network) return
        this.endTransportWaits(network)
        this.account.setConnection(0, 0)
        this.files.cancelAll()
        this.invalidate(error)
        this.restoring = null
        if (!network.recovering) this.network = null
      },
      onFrame: (frame, connection) => {
        if (frame.kind === 9 || frame.kind === 10 || (frame.kind === 5 && frame.type === 60004))
          return this.files.accept(frame, connection)
        if (frame.kind === 5 && frame.type === A.ACCOUNT_EVENT_SESSION_REPLACED) {
          if (this.account.applyEvent(frame.payload) === A.ACCOUNT_OK) {
            this.hasIdentity = false
            this.lastSessionMarker = ''
            this.invalidate()
            // 先消费当前回调，随后关闭这一代网络，避免回调中销毁正在推进的实例。
            Promise.resolve().then(() => { if (this.network === network) this.forget() })
          }
        }
        return this.options.onFrame ? this.options.onFrame(frame) !== false : true
      }
    })
    network = this.options.createTransport ? this.options.createTransport(settings) : createServiceClient(settings)
    this.network = network
    const connecting = this.waitOnTransport(network, network.connect()).then(async () => {
      if (this.closed || this.network !== network) throw new Error('旧连接已作废')
      if (!initialized) this.activate(network)
      if (this.restoring) await this.restoring
      return network
    })
    this.connecting = connecting
    try { return await connecting } finally { if (this.connecting === connecting) this.connecting = null }
  }

  activate(network) {
    if (this.closed || this.network !== network) return
    const generation = this.nextConnection()
    this.account.setConnection(generation[0], generation[1])
    if (!this.hasIdentity || this.authenticating) return
    const account = this.account
    const began = this.clockNow()
    const restoring = this.waitOnTransport(network, account.request(network, A.ACCOUNT_REFRESH_SESSION, new Uint8Array(0), 10000)).then(result => {
      if (!this.isCurrent(network, account, generation)) throw staleResult()
      this.applyState(result.state, result.response, began)
    }).catch(error => {
      if (this.isCurrent(network, account, generation)) {
        this.invalidate(error)
        this.accountFailure(error)
      }
      throw error
    }).finally(() => { if (this.restoring === restoring) this.restoring = null })
    this.restoring = restoring
    restoring.catch(() => {}) // 后台恢复失败已回到非法状态；主动调用者仍能收到原错误。
  }

  applyState(bytes, response, requestBegan) {
    const message = new NetInterfaceMessage(this.runtime)
    const proof = new NetInterfaceMessage(this.runtime)
    try {
      message.parse(bytes)
      proof.parse(response)
      const userId = V.text(message, A.ACCOUNT_FIELD_USER_ID)
      const login = V.text(message, A.ACCOUNT_FIELD_LOGIN)
      const serverUtc = V.time(message, A.ACCOUNT_FIELD_SERVER_UTC)
      // 将整个往返时间计入服务器时间上界，避免业务排队延迟延长VIP有效期。
      const utc = serverUtc + (requestBegan === undefined ? 0 : Math.max(0, Math.ceil((this.clockNow() - requestBegan) / 1000)))
      const expires = V.time(message, A.ACCOUNT_FIELD_SESSION_EXPIRES)
      const until = V.time(message, A.ACCOUNT_FIELD_VIP_UNTIL)
      const level = V.integer(message, A.ACCOUNT_FIELD_VIP_LEVEL)
      const session = V.text(proof, A.ACCOUNT_FIELD_GENERATION)
      if (V.integer(message, A.ACCOUNT_FIELD_CONNECTED) !== 1 || V.integer(message, A.ACCOUNT_FIELD_AUTHENTICATED) !== 1 || !userId || !login ||
        utc <= 0 || expires <= utc || level < 0 || level > 100 || !/^[0-9a-f]{32}$/.test(session))
        throw new Error('AccountServer尚未确认当前身份')
      const acceptedAt = this.clockNow()
      this.hasIdentity = true
      this.lastSessionMarker = userId + ':' + session
      const identity = { userId, login, vipLevel: level, vipUntil: until, serverUtc: utc,
        connected: true, recovering: false, connectionStatus: 'verified', cacheOwner: userId, sessionMarker: userId + ':' + session,
        phone: V.text(message, A.ACCOUNT_FIELD_PHONE), phoneDisplay: V.text(message, A.ACCOUNT_FIELD_PHONE_DISPLAY),
        phoneBound: V.integer(message, A.ACCOUNT_FIELD_PHONE_BOUND) === 1,
        bindPhoneRequired: V.integer(message, A.ACCOUNT_FIELD_BIND_PHONE_REQUIRED) === 1,
        passwordChangeRequired: V.integer(message, A.ACCOUNT_FIELD_PASSWORD_CHANGE_REQUIRED) === 1 }
      this.onlineIdentity = identity
      const refresh = () => {
        if (this.onlineIdentity !== identity) return
        if (!this.network || !this.network.ready) { this.invalidate(); return }
        let elapsed
        try { elapsed = Math.max(0, Math.floor((this.clockNow() - acceptedAt) / 1000)) } catch (_) { return }
        if (utc + elapsed >= expires) { this.invalidate(); return }
        const vip = identity.vipLevel > 0 && identity.vipUntil > utc + elapsed
        this.publish(Object.assign({}, identity, { vipLevel: vip ? identity.vipLevel : 0,
          vipRemainingSeconds: vip ? Math.max(0, identity.vipUntil - utc - elapsed) : 0,
          userCategory: vip ? 'vip' : 'normal',
          userCategoryText: vip ? 'VIP用户' : '普通用户' }))
        const remaining = Math.max(1, (expires - utc - elapsed) * 1000)
        this.expiryTimer = setTimeout(refresh, Math.min(2147483647, vip ? Math.max(1, (until - utc - elapsed) * 1000) : 2147483647, remaining))
      }
      clearTimeout(this.expiryTimer)
      refresh()
    } finally { message.dispose(); proof.dispose() }
  }

  async accountRequest(operation, parameters, timeout) {
    const network = await this.ensureConnected()
    const account = this.account
    const generation = this.connection.slice()
    const began = this.clockNow()
    try {
      const result = await this.waitOnTransport(network, account.request(network, operation, parameters, timeout || 10000))
      if (!this.isCurrent(network, account, generation)) throw staleResult()
      if ([A.ACCOUNT_REGISTER_PASSWORD, A.ACCOUNT_LOGIN_PASSWORD, A.ACCOUNT_LOGIN_SMS, A.ACCOUNT_LOGIN_WECHAT,
        A.ACCOUNT_LOGIN_QQ, A.ACCOUNT_QUERY_STATE, A.ACCOUNT_REFRESH_SESSION, A.ACCOUNT_REQUIRE_VIP,
        A.ACCOUNT_BIND_PHONE].includes(operation)) this.applyState(result.state, result.response, began)
      return result
    } catch (error) {
      if (!this.isCurrent(network, account, generation)) throw staleResult()
      this.accountFailure(error)
      throw error
    }
  }

  async accountFields(operation, fields = {}) {
    const message = new NetInterfaceMessage(this.runtime)
    let bytes
    try {
      for (const key of Object.keys(fields)) {
        const value = fields[key]
        if (typeof value === 'string') V.setText(message, Number(key), value)
        else {
          if (!Number.isInteger(value)) throw new Error('账号参数非法')
          const number = new Uint8Array(4)
          new DataView(number.buffer).setInt32(0, value, true)
          message.setValue(0, Number(key), 1, number)
        }
      }
      bytes = message.encode()
    } finally { message.dispose() }
    try { return await this.accountRequest(operation, bytes) } finally { bytes.fill(0) }
  }

  async accountChannels() {
    const result = await this.accountFields(A.ACCOUNT_QUERY_CHANNELS)
    const message = new NetInterfaceMessage(this.runtime)
    try {
      message.parse(result.response)
      return { sms: V.integer(message, A.ACCOUNT_FIELD_SMS_ENABLED) === 1,
        wechat: V.integer(message, A.ACCOUNT_FIELD_WECHAT_ENABLED) === 1,
        qq: V.integer(message, A.ACCOUNT_FIELD_QQ_ENABLED) === 1,
        math: V.integer(message, A.ACCOUNT_FIELD_MATH_ENABLED) === 1 }
    } finally { message.dispose() }
  }

  async sendSms(phone, purpose) {
    const result = await this.accountFields(A.ACCOUNT_SEND_SMS,
      { [A.ACCOUNT_FIELD_PHONE]: phone, [A.ACCOUNT_FIELD_PURPOSE]: purpose })
    const message = new NetInterfaceMessage(this.runtime)
    try {
      message.parse(result.response)
      return { challenge: V.text(message, A.ACCOUNT_FIELD_CHALLENGE), expires: V.time(message, A.ACCOUNT_FIELD_QUESTION_EXPIRES) }
    } finally { message.dispose() }
  }

  async signInProvider(operation, fields) {
    if (this.authenticating) throw new Error('正在验证账号，请稍候')
    this.authenticating = true
    try {
      await this.accountFields(operation, fields)
      const profile = await this.request({ url: '/api/auth/session', method: 'GET' })
      if (profile.statusCode !== 200 || !profile.data.ok || !profile.data.account) throw new Error('账号业务资料暂不可用')
      return Object.assign({}, profile.data, { token: this.state.sessionMarker })
    } finally { this.authenticating = false }
  }

  loginSms(challenge, code) {
    return this.signInProvider(A.ACCOUNT_LOGIN_SMS, { [A.ACCOUNT_FIELD_CHALLENGE]: challenge, [A.ACCOUNT_FIELD_CODE]: code })
  }

  loginExternal(provider, authorization) {
    if (provider !== 'wechat' && provider !== 'qq') throw new Error('登录渠道非法')
    return this.signInProvider(provider === 'wechat' ? A.ACCOUNT_LOGIN_WECHAT : A.ACCOUNT_LOGIN_QQ,
      { [A.ACCOUNT_FIELD_AUTHORIZATION]: authorization })
  }

  async bindPhone(challenge, code) {
    await this.accountFields(A.ACCOUNT_BIND_PHONE, { [A.ACCOUNT_FIELD_CHALLENGE]: challenge, [A.ACCOUNT_FIELD_CODE]: code })
    return this.snapshot()
  }

  async verifyPasswordSms(challenge, code) {
    const result = await this.accountFields(A.ACCOUNT_VERIFY_PASSWORD_SMS,
      { [A.ACCOUNT_FIELD_CHALLENGE]: challenge, [A.ACCOUNT_FIELD_CODE]: code })
    const state = new NetInterfaceMessage(this.runtime)
    try {
      state.parse(result.state)
      if (V.integer(state, A.ACCOUNT_FIELD_PASSWORD_VERIFIED) !== 1) throw new Error('短信验证尚未完成')
      return { verified: true, expires: V.time(state, A.ACCOUNT_FIELD_VERIFICATION_EXPIRES) }
    } finally { state.dispose() }
  }

  async resetPassword(password) {
    await this.accountFields(A.ACCOUNT_RESET_PASSWORD, { [A.ACCOUNT_FIELD_NEW_PASSWORD]: password })
    this.forget()
    return { ok: true }
  }

  async signIn(login, password, nickname, register) {
    if (this.authenticating) throw new Error('正在验证账号，请稍候')
    this.authenticating = true
    try {
      this.forget()
      const parameters = new NetInterfaceMessage(this.runtime)
      let bytes
      try {
        V.setText(parameters, A.ACCOUNT_FIELD_LOGIN, login)
        V.setText(parameters, A.ACCOUNT_FIELD_PASSWORD, password)
        if (register && nickname) V.setText(parameters, P.NICKNAME, nickname)
        bytes = parameters.encode()
      } finally { parameters.dispose() }
      try { await this.accountRequest(register ? A.ACCOUNT_REGISTER_PASSWORD : A.ACCOUNT_LOGIN_PASSWORD, bytes) }
      finally { bytes.fill(0) }
      const profile = await this.request({ url: '/api/auth/session', method: 'GET', nickname: register ? nickname : '' })
      if (profile.statusCode !== 200 || !profile.data.ok || !profile.data.account)
        throw new Error(profile.data.message || '账号业务资料暂不可用')
      return Object.assign({}, profile.data, { token: this.state.sessionMarker })
    } catch (error) { this.forget(); throw error } finally { this.authenticating = false }
  }

  // 共享Account先为同一个请求号建立QUERY_STATE。只在其外部载荷追加Cook业务，
  // 回来后把AccountServer原证明交还SDK，并保留原业务响应。
  async request(options) {
    const network = await this.ensureConnected()
    const account = this.account
    const generation = this.connection.slice()
    const began = this.clockNow()
    if (options.isCancelled && options.isCancelled()) throw new Error('请求已取消')
    let envelope
    const build = proof => {
      const message = new NetInterfaceMessage(this.runtime)
      try {
        message.parse(proof)
        const method = options.method || 'GET'
        let uri = options.url
        if (method === 'GET' && options.data) {
          const query = Object.keys(options.data).filter(key => options.data[key] !== undefined)
            .map(key => encodeURIComponent(key) + '=' + encodeURIComponent(String(options.data[key]))).join('&')
          if (query) uri += (uri.indexOf('?') < 0 ? '?' : '&') + query
        }
        V.setText(message, P.METHOD, method)
        V.setText(message, P.URI, uri)
        if (options.nickname) V.setText(message, P.NICKNAME, options.nickname)
        const headers = Object.assign({}, options.headers || options.header || {})
        delete headers.Authorization
        delete headers.authorization
        V.setText(message, P.HEADERS, JSON.stringify(headers))
        if (method !== 'GET' && options.data !== undefined) {
          const body = V.binary(options.data) || V.encode(JSON.stringify(options.data))
          if (body.length > 786432) throw new Error('业务请求超限，请使用文件上传接口')
          message.setValue(0, P.BODY, 5, body)
        }
        return message.encode()
      } finally { proof.fill(0); message.dispose() }
    }
    if (options.url === '/api/health' && (options.method || 'GET') === 'GET') {
      const bytes = await this.waitOnTransport(network, network.requestWithBuilder(this.product, P.REQUEST, () => build(new Uint8Array(0)), options.timeout || 10000))
      const message = new NetInterfaceMessage(this.runtime)
      try {
        if (!this.isCurrent(network, account, generation)) throw staleResult()
        message.parse(bytes)
        return { statusCode: V.integer(message, P.STATUS), header: JSON.parse(V.text(message, P.HEADERS)),
          data: JSON.parse(V.decode(V.value(message, P.BODY, 5))) }
      } finally { bytes.fill(0); message.dispose() }
    }
    const submission = {
      messageType: options.fileInfo ? P.FILE_INFO : P.REQUEST,
      encode: build,
      onPending: options.onPending,
      decode: bytes => {
        const message = new NetInterfaceMessage(this.runtime)
        try {
          message.parse(bytes)
          envelope = { statusCode: V.integer(message, P.STATUS), contentType: V.text(message, P.CONTENT_TYPE),
            header: JSON.parse(V.text(message, P.HEADERS)), bytes: V.value(message, P.BODY, 5) }
          return V.value(message, P.PROOF, 5)
        } finally { message.dispose() }
      }
    }
    try {
      const verified = await this.waitOnTransport(network, account.request(network, A.ACCOUNT_QUERY_STATE, new Uint8Array(0),
        Math.max(1, Math.min(60000, options.timeout || 30000)), submission))
      if (!this.isCurrent(network, account, generation)) throw staleResult()
      this.applyState(verified.state, verified.response, began)
      const data = envelope.contentType.indexOf('application/json') >= 0 ? JSON.parse(V.decode(envelope.bytes)) : envelope.bytes.buffer
      if (data && data.account && data.account.userId !== this.state.userId) throw new Error('账号资料身份不一致')
      if (data && data.account) data.account = Object.assign({}, data.account, {
        userCategory: this.state.userCategory, userCategoryText: this.state.userCategoryText,
        vipLevel: this.state.vipLevel, vipUntil: this.state.vipUntil, serverUtc: this.state.serverUtc
      })
      return Object.assign({}, envelope, { data })
    } catch (error) {
      if (!this.isCurrent(network, account, generation)) throw staleResult()
      // Cancellation, timeout and service pressure do not revoke an otherwise
      // verified account. Disconnect/expiry and Account rejection do revoke it.
      this.accountFailure(error)
      throw error
    }
  }

  async logout() {
    try { await this.accountRequest(A.ACCOUNT_LOGOUT, new Uint8Array(0), 5000) }
    finally { this.forget() }
    return { ok: true }
  }

  disconnect() {
    this.files.cancelAll()
    const network = this.network
    this.network = null
    this.connecting = null
    this.restoring = null
    if (this.account.handle) this.account.setConnection(0, 0)
    this.invalidate()
    if (network) {
      this.endTransportWaits(network)
      network.dispose()
    }
  }

  forget() {
    this.vip.reset()
    this.hasIdentity = false
    this.lastSessionMarker = ''
    this.disconnect()
    this.account.dispose()
    if (!this.closed) this.account = new NetAccountClient(this.accountRuntime, this.product)
  }

  dispose() {
    if (this.closed) return
    this.closed = true
    this.forget()
    this.listeners.clear()
  }
}

module.exports = { CookGatewayClient, invalidState }
