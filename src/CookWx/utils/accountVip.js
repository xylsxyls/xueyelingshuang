'use strict'

const A = require('../cache/AccountProtocol')
const { NetInterfaceMessage } = require('../network/NetInterfaceMessage')
const V = require('./cookGatewayValues')

// Owns one in-memory order intent. Account remains responsible for credentials,
// order validation and fulfillment. A failed write is never replayed here.
class AccountVip {
  constructor(client) {
    this.client = client
    this.revision = 0
    this.reset()
  }

  reset() {
    ++this.revision
    this.busy = false
    this.order = null
    this.key = ''
  }

  snapshot() { return this.order ? Object.assign({}, this.order) : null }

  check(ticket) {
    const state = this.client.snapshot()
    if (ticket.revision !== this.revision || ticket.account !== this.client.account ||
      !state.connected || state.userId !== ticket.userId) throw new Error('登录已变化，请重新打开会员页面')
  }

  async run(action) {
    if (this.busy) throw new Error('会员操作正在确认，请稍候')
    this.busy = true
    const ticket = { revision: this.revision, account: this.client.account }
    try {
      await this.client.ensureConnected()
      if (!this.client.snapshot().connected && this.client.hasIdentity)
        await this.client.accountFields(A.ACCOUNT_QUERY_STATE)
      ticket.userId = this.client.snapshot().userId
      this.check(ticket)
      if (!ticket.userId) throw new Error('请先登录后再操作')
      return await action(ticket)
    } finally {
      if (ticket.revision === this.revision) this.busy = false
    }
  }

  async readOrder(ticket, operation, fields) {
    const result = await this.client.accountFields(operation, fields)
    this.check(ticket)
    const message = new NetInterfaceMessage(this.client.runtime)
    try {
      message.parse(result.response)
      const order = {
        id: V.text(message, A.ACCOUNT_FIELD_ORDER_ID),
        questionId: V.text(message, A.ACCOUNT_FIELD_QUESTION_ID),
        question: V.text(message, A.ACCOUNT_FIELD_QUESTION),
        expires: V.time(message, A.ACCOUNT_FIELD_QUESTION_EXPIRES),
        fulfilledUntil: V.time(message, A.ACCOUNT_FIELD_FULFILLED_UNTIL),
        attempts: V.integer(message, A.ACCOUNT_FIELD_ATTEMPTS_LEFT),
        state: V.integer(message, A.ACCOUNT_FIELD_ORDER_STATE),
        duration: V.integer(message, A.ACCOUNT_FIELD_DURATION_SECONDS)
      }
      if (!order.id || !order.questionId || order.attempts < 0 || order.duration <= 0 ||
        ![A.ACCOUNT_ORDER_PENDING, A.ACCOUNT_ORDER_FULFILLED, A.ACCOUNT_ORDER_CANCELLED,
          A.ACCOUNT_ORDER_EXPIRED, A.ACCOUNT_ORDER_EXHAUSTED].includes(order.state)) throw new Error('会员订单响应无效，请查询确认')
      this.order = order
      return this.snapshot()
    } finally { message.dispose() }
  }

  async syncIdentity(ticket) {
    await this.client.accountFields(A.ACCOUNT_QUERY_STATE)
    this.check(ticket)
  }

  status() {
    return this.run(async ticket => {
      await this.syncIdentity(ticket)
      const channels = await this.client.accountChannels()
      this.check(ticket)
      if (this.order) await this.readOrder(ticket, A.ACCOUNT_QUERY_ORDER, { [A.ACCOUNT_FIELD_ORDER_ID]: this.order.id })
      return { math: channels.math, order: this.snapshot() }
    })
  }

  create() {
    return this.run(async ticket => {
      if (this.order && this.order.state === A.ACCOUNT_ORDER_PENDING)
        return this.readOrder(ticket, A.ACCOUNT_QUERY_ORDER, { [A.ACCOUNT_FIELD_ORDER_ID]: this.order.id })
      // A completed/cancelled order starts a new explicit intent. If creation
      // times out, keep the same key so the next explicit attempt cannot double-create.
      if (this.order) { this.order = null; this.key = '' }
      if (!this.key) {
        const random = await this.client.runtime.randomSource(16)
        const bytes = random instanceof Uint8Array ? random : new Uint8Array(random)
        try {
          this.check(ticket)
          if (bytes.length !== 16 || !bytes.some(value => value !== 0)) throw new Error('无法创建订单标识')
          this.key = Array.from(bytes, value => value.toString(16).padStart(2, '0')).join('')
        } finally { if (bytes && bytes.fill) bytes.fill(0) }
      }
      return this.readOrder(ticket, A.ACCOUNT_CREATE_MATH_ORDER, { [A.ACCOUNT_FIELD_IDEMPOTENCY_KEY]: this.key })
    })
  }

  orderFields() {
    if (!this.order) throw new Error('请先创建会员测试订单')
    return { [A.ACCOUNT_FIELD_ORDER_ID]: this.order.id }
  }

  refreshQuestion() {
    return this.run(ticket => this.readOrder(ticket, A.ACCOUNT_REFRESH_QUESTION, this.orderFields()))
  }

  query() {
    return this.run(async ticket => {
      const order = await this.readOrder(ticket, A.ACCOUNT_QUERY_ORDER, this.orderFields())
      await this.syncIdentity(ticket)
      return order
    })
  }

  answer(value) {
    return this.run(async ticket => {
      if (!/^-?\d{1,10}$/.test(String(value)) || !Number.isInteger(Number(value)) ||
        Number(value) < -2147483648 || Number(value) > 2147483647) throw new Error('请输入有效的整数答案')
      const fields = Object.assign(this.orderFields(), {
        [A.ACCOUNT_FIELD_QUESTION_ID]: this.order.questionId, [A.ACCOUNT_FIELD_ANSWER]: Number(value)
      })
      let order
      try { order = await this.readOrder(ticket, A.ACCOUNT_ANSWER_QUESTION, fields) }
      catch (error) {
        if ([A.ACCOUNT_WRONG_ANSWER, A.ACCOUNT_ATTEMPTS_EXHAUSTED, A.ACCOUNT_EXPIRED].includes(error.accountResult)) {
          try { await this.readOrder(ticket, A.ACCOUNT_QUERY_ORDER, this.orderFields()) } catch (_) {}
        }
        throw error
      }
      // Fulfillment and visible identity are separate results. Preserve the
      // confirmed order if this read fails; query it rather than answering again.
      await this.syncIdentity(ticket)
      return order
    })
  }

  cancel() {
    return this.run(ticket => this.readOrder(ticket, A.ACCOUNT_CANCEL_ORDER, this.orderFields()))
  }
}

module.exports = { AccountVip }