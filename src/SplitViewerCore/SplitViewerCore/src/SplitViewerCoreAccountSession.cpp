#include "SplitViewerCoreAccountSession.h"
#include "SplitViewerCoreAccountMessage.h"
#include "SplitViewerCoreGatewayRuntime.h"
#include "CSystem/CSystemAPI.h"
#include <cstring>
#include <cstdlib>
#include "LogManager/LogManagerAPI.h"

SplitViewerCoreAccountSession::SplitViewerCoreAccountSession(const SplitViewerCoreAccountConfig& config) :
m_config(config),
m_events(false),
m_eventCount(0),
m_overflow(false),
m_closing(false),
m_released(false),
m_prepareAgainAt(0),
m_hadIdentity(false),
m_generation(0),
m_request(0),
m_operation(0),
m_action(SPLITVIEWER_ACCOUNT_NONE),
m_startedMs(0),
m_followUp(0),
m_refreshAt(0),
m_observedAt(0)
{
}

SplitViewerCoreAccountSession::~SplitViewerCoreAccountSession()
{
    close();
    clearRequest();
    m_account.uninit();
    m_sender.reset();
    m_network.shutdown();
}

uint64_t SplitViewerCoreAccountSession::now()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool SplitViewerCoreAccountSession::init()
{
    LockFreeQueuePoolConfig pool;
    pool.initialCapacity = (static_cast<size_t>(m_config.m_maxEvents) + 1) * 2;
    pool.maximumCapacity = static_cast<int64_t>(pool.initialCapacity);
    pool.maximumProducers = m_config.m_eventProducers;
    if (m_events.configurePool(pool) != LockFreeQueueSuccess || m_events.tryInit() != LockFreeQueueSuccess)
    {
        return false;
    }
    return m_account.init(PROJECT_SPLIT_VIEWER) == ACCOUNT_OK && initNetwork();
}

bool SplitViewerCoreAccountSession::initNetwork()
{
    NetInterfaceClientCallbacks callbacks = {};
    callbacks.structSize = sizeof(callbacks);
    callbacks.version = 1;
    callbacks.context = this;
    callbacks.ready = &SplitViewerCoreAccountSession::ready;
    callbacks.result = &SplitViewerCoreAccountSession::result;
    callbacks.frame = &SplitViewerCoreAccountSession::frame;
    callbacks.closed = &SplitViewerCoreAccountSession::closed;
    return m_network.init(m_config, callbacks) == NI_OK;
}

bool SplitViewerCoreAccountSession::capture(uint32_t kind, uint64_t generation, uint64_t request,
    uint32_t product, uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    const bool retryable = kind == 3;
    if (size > m_config.m_maxBodyBytes || (size != 0 && bytes == nullptr))
    {
        m_overflow.store(true);
        return false;
    }
    const uint32_t limit = m_config.m_maxEvents - (retryable ? m_config.m_eventControlReserve : 0);
    uint32_t count = m_eventCount.load();
    do
    {
        if (count >= limit)
        {
            if (!retryable)
            {
                m_overflow.store(true);
            }
            return false;
        }
    } while (!m_eventCount.compare_exchange_weak(count, count + 1));
    try
    {
        auto owned = std::make_shared<SplitViewerCoreAccountEvent>();
        SplitViewerCoreAccountEvent& event = *owned;
        event.m_kind = kind;
        event.m_generation = generation;
        event.m_request = request;
        event.m_product = product;
        event.m_operation = operation;
        event.m_status = status;
        if (size != 0)
        {
            event.m_body.assign(bytes, bytes + size);
        }
        // 控制通知不可重投；按已配置的生产者数有界重试瞬时争用，串行回调不等待空槽。
        const uint32_t attempts = retryable ? 1 : m_config.m_eventProducers;
        for (uint32_t i = 0; i < attempts; ++i)
        {
            const LockFreeQueueResult result = m_events.tryPush(owned);
            if (result == LockFreeQueueSuccess)
            {
                return true;
            }
            if (result != LockFreeQueueBusy)
            {
                break;
            }
        }
    }
    catch (...)
    {
        // 发布失败不转移所有权；回滚预约，避免容量永久泄漏。
    }
    m_eventCount.fetch_sub(1);
    if (!retryable)
    {
        m_overflow.store(true);
    }
    return false;
}

void SplitViewerCoreAccountSession::ready(void* context, uint64_t generation, uint32_t requests, uint32_t chunk)
{
    (void)requests;
    (void)chunk;
    static_cast<SplitViewerCoreAccountSession*>(context)->capture(1, generation, 0, 0, 0, 0, nullptr, 0);
}

void SplitViewerCoreAccountSession::result(void* context, uint64_t generation, uint64_t request,
    uint32_t product, uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    static_cast<SplitViewerCoreAccountSession*>(context)->capture(
        2, generation, request, product, operation, status, bytes, size);
}

int32_t SplitViewerCoreAccountSession::frame(void* context, uint64_t generation, const NetInterfaceFrame* value)
{
    if (value != nullptr && value->m_kind == NI_EVENT && value->m_productId == PROJECT_SPLIT_VIEWER &&
        value->m_messageType == ACCOUNT_EVENT_SESSION_REPLACED)
    {
        return static_cast<SplitViewerCoreAccountSession*>(context)->capture(3, generation, 0,
            value->m_productId, value->m_messageType, 0, value->m_payload, value->m_payloadSize) ? 1 : 0;
    }
    return 1;
}

void SplitViewerCoreAccountSession::closed(void* context, uint64_t generation, int32_t reason, int32_t detail)
{
    (void)reason;
    (void)detail;
    static_cast<SplitViewerCoreAccountSession*>(context)->capture(4, generation, 0, 0, 0, 0, nullptr, 0);
}

int32_t SplitViewerCoreAccountSession::prepared(void* context, uint64_t request, uint32_t operation)
{
    auto* session = static_cast<SplitViewerCoreAccountSession*>(context);
    if (session->m_closing || session->m_request != 0 || request == 0 || operation != session->m_operation)
    {
        return NI_INVALID_STATE;
    }
    session->m_request = request;
    return NI_OK;
}

bool SplitViewerCoreAccountSession::startsSession(uint32_t operation)
{
    return operation == ACCOUNT_REGISTER_PASSWORD || operation == ACCOUNT_LOGIN_PASSWORD ||
        operation == ACCOUNT_LOGIN_SMS || operation == ACCOUNT_LOGIN_WECHAT || operation == ACCOUNT_LOGIN_QQ;
}

void SplitViewerCoreAccountSession::observe(uint32_t transport, int32_t result)
{
    if (m_operation == 0)
    {
        return;
    }
    if (m_config.m_requestFinished != nullptr)
    {
        try
        {
            m_config.m_requestFinished(m_config.m_observerContext, m_generation, m_request, m_operation,
                transport, result, now() - m_startedMs);
        }
        catch (...)
        {
            // 诊断观察者失败不能改变业务终态或泄漏其借用的上下文
            LOGERROR("Account request observer failed, operation=%u", m_operation);
        }
    }
}

void SplitViewerCoreAccountSession::clearOrder()
{
    m_order.clear();
    m_questionId.clear();
    m_orderKey.clear();
    m_state.m_question.clear();
    m_state.m_questionExpires = 0;
    m_state.m_orderReady = false;
    m_state.m_orderFulfilled = false;
    m_state.m_orderDurationSeconds = 0;
}

void SplitViewerCoreAccountSession::clearRequest()
{
    m_request = 0;
    m_operation = 0;
    m_startedMs = 0;
}

void SplitViewerCoreAccountSession::invalidate()
{
    if (m_request != 0)
    {
        m_account.cancel(m_request);
        m_network.cancel(m_request);
        observe(m_closing ? NI_RPC_CANCELLED : NI_RPC_UNAVAILABLE,
            m_closing ? ACCOUNT_CANCELLED : ACCOUNT_UNAVAILABLE);
    }
    m_account.setConnection(0);
    clearRequest();
    m_followUp = 0;
    m_state.m_connected = false;
    m_state.m_busy = false;
    m_state.m_mathEnabled = false;
    m_state.m_orderReady = false;
    m_state.m_orderFulfilled = false;
    m_state.m_question.clear();
    m_state.m_result = ACCOUNT_UNAVAILABLE;
    copyIdentity();
}

void SplitViewerCoreAccountSession::copyIdentity()
{
    uint8_t bytes[8192];
    uint32_t size = 0;
    SplitViewerCoreAccountMessage message;
    if (m_account.copyState(bytes, sizeof(bytes), &size) == NI_OK && message.parse(bytes, size))
    {
        m_state.m_authenticated = message.number(ACCOUNT_FIELD_AUTHENTICATED) == 1 &&
            message.number(ACCOUNT_FIELD_CONNECTED) == 1;
        m_state.m_login = m_state.m_authenticated ? message.text(ACCOUNT_FIELD_LOGIN) : std::string();
        m_state.m_vipLevel = m_state.m_authenticated ?
            static_cast<uint32_t>(message.number(ACCOUNT_FIELD_VIP_LEVEL)) : 0;
        m_state.m_vipUntil = m_state.m_authenticated ? message.number(ACCOUNT_FIELD_VIP_UNTIL) : 0;
        const int64_t serverUtc = message.number(ACCOUNT_FIELD_SERVER_UTC);
        if (serverUtc != m_state.m_serverUtc)
        {
            m_state.m_serverUtc = serverUtc;
            m_observedAt = now();
            m_state.m_observedAgeSeconds = 0;
        }
    }
    else
    {
        m_state.m_authenticated = false;
        m_state.m_login.clear();
        m_state.m_vipLevel = 0;
        m_state.m_vipUntil = 0;
    }
    NetInterface::wipe(bytes, sizeof(bytes));
    ++m_state.m_revision;
}

void SplitViewerCoreAccountSession::copyOrder()
{
    uint8_t bytes[8192];
    uint32_t size = 0;
    SplitViewerCoreAccountMessage message;
    if (m_account.copyResponse(bytes, sizeof(bytes), &size) == NI_OK && message.parse(bytes, size))
    {
        const std::string order = message.text(ACCOUNT_FIELD_ORDER_ID);
        if (!order.empty())
        {
            m_order = order;
            m_state.m_orderDurationSeconds = static_cast<uint32_t>(message.number(ACCOUNT_FIELD_DURATION_SECONDS));
            m_questionId = message.text(ACCOUNT_FIELD_QUESTION_ID);
            m_state.m_question = message.text(ACCOUNT_FIELD_QUESTION);
            m_state.m_questionExpires = message.number(ACCOUNT_FIELD_QUESTION_EXPIRES);
            m_state.m_orderFulfilled = message.number(ACCOUNT_FIELD_ORDER_STATE) == ACCOUNT_ORDER_FULFILLED;
            m_state.m_orderReady = !m_state.m_orderFulfilled &&
                message.number(ACCOUNT_FIELD_ORDER_STATE) == ACCOUNT_ORDER_PENDING && !m_questionId.empty();
        }
    }
    NetInterface::wipe(bytes, sizeof(bytes));
}

bool SplitViewerCoreAccountSession::begin(uint32_t operation, const std::vector<uint8_t>& parameters,
    SplitViewerCoreAccountAction action)
{
    if (m_request != 0 || !m_state.m_connected)
    {
        return false;
    }
    m_operation = operation;
    m_action = action;
    m_startedMs = now();
    uint64_t request = 0;
    const int32_t submitted = m_account.request(operation,
        parameters.empty() ? nullptr : parameters.data(), static_cast<uint32_t>(parameters.size()),
        m_config.m_requestTimeoutMs, &request);
    if (submitted != NI_OK)
    {
        // Account已取消失败预留和等待；本层不重复post或重放写入
        m_state.m_result = submitted == NI_LIMIT_EXCEEDED ? ACCOUNT_BUSY :
            submitted == NI_INVALID_ARGUMENT || submitted == NI_INVALID_STATE ? ACCOUNT_INVALID : ACCOUNT_UNAVAILABLE;
        observe(submitted == NI_LIMIT_EXCEEDED ? NI_RPC_BUSY : NI_RPC_UNAVAILABLE, m_state.m_result);
        clearRequest();
        copyIdentity();
        m_state.m_completedAction = action;
        m_state.m_busy = false;
        ++m_state.m_revision;
        return false;
    }
    m_state.m_busy = true;
    ++m_state.m_revision;
    return true;
}

bool SplitViewerCoreAccountSession::submit(const SplitViewerCoreAccountCommand& command)
{
    if (m_closing || m_state.m_busy || !m_state.m_connected || command.m_login.size() > 128 || command.m_password.size() > 128)
    {
        return false;
    }
    SplitViewerCoreAccountMessage parameters;
    uint32_t operation = 0;
    bool valid = true;
    switch (command.m_action)
    {
    case SPLITVIEWER_ACCOUNT_LOGIN:
    case SPLITVIEWER_ACCOUNT_REGISTER:
        operation = command.m_action == SPLITVIEWER_ACCOUNT_LOGIN ? ACCOUNT_LOGIN_PASSWORD : ACCOUNT_REGISTER_PASSWORD;
        valid = parameters.text(ACCOUNT_FIELD_LOGIN, command.m_login) &&
            parameters.text(ACCOUNT_FIELD_PASSWORD, command.m_password);
        break;
    case SPLITVIEWER_ACCOUNT_REFRESH:
        operation = ACCOUNT_QUERY_STATE;
        break;
    case SPLITVIEWER_ACCOUNT_LOGOUT:
        operation = ACCOUNT_LOGOUT;
        break;
    case SPLITVIEWER_ACCOUNT_RENEW_SESSION:
        operation = ACCOUNT_REFRESH_SESSION;
        break;
    case SPLITVIEWER_ACCOUNT_CREATE_ORDER:
        if (!m_state.m_authenticated || !m_state.m_mathEnabled)
        {
            return false;
        }
        if (m_state.m_orderFulfilled)
        {
            m_order.clear();
            m_questionId.clear();
            m_orderKey.clear();
            m_state.m_orderFulfilled = false;
            m_state.m_orderReady = false;
        }
        if (m_orderKey.empty())
        {
            m_orderKey = CSystem::uuid(0);
        }
        operation = ACCOUNT_CREATE_MATH_ORDER;
        valid = m_orderKey.size() == 32 && parameters.text(ACCOUNT_FIELD_IDEMPOTENCY_KEY, m_orderKey);
        break;
    case SPLITVIEWER_ACCOUNT_REFRESH_QUESTION:
    case SPLITVIEWER_ACCOUNT_QUERY_ORDER:
    case SPLITVIEWER_ACCOUNT_ANSWER:
    case SPLITVIEWER_ACCOUNT_CANCEL_ORDER:
        if (!m_state.m_authenticated || m_order.empty())
        {
            return false;
        }
        operation = command.m_action == SPLITVIEWER_ACCOUNT_REFRESH_QUESTION ? ACCOUNT_REFRESH_QUESTION :
            command.m_action == SPLITVIEWER_ACCOUNT_QUERY_ORDER ? ACCOUNT_QUERY_ORDER :
            command.m_action == SPLITVIEWER_ACCOUNT_CANCEL_ORDER ? ACCOUNT_CANCEL_ORDER : ACCOUNT_ANSWER_QUESTION;
        valid = parameters.text(ACCOUNT_FIELD_ORDER_ID, m_order);
        if (command.m_action == SPLITVIEWER_ACCOUNT_ANSWER)
        {
            valid = valid && m_state.m_orderReady && !m_questionId.empty() &&
                parameters.text(ACCOUNT_FIELD_QUESTION_ID, m_questionId) && parameters.number(ACCOUNT_FIELD_ANSWER, command.m_answer);
        }
        break;
    default:
        return false;
    }
    std::vector<uint8_t> bytes;
    bool accepted = false;
    if (valid && parameters.encode(bytes))
    {
        accepted = begin(operation, bytes, command.m_action);
    }
    if (!bytes.empty())
    {
        NetInterface::wipe(bytes.data(), static_cast<uint32_t>(bytes.size()));
    }
    return accepted;
}

void SplitViewerCoreAccountSession::complete(const SplitViewerCoreAccountEvent& event)
{
    if (event.m_product != PROJECT_SPLIT_VIEWER || event.m_request != m_request ||
        event.m_generation != m_generation || event.m_operation != m_operation || m_request == 0)
    {
        return;
    }
    const uint32_t operation = m_operation;
    const SplitViewerCoreAccountAction action = m_action;
    const int32_t result = m_account.applyResponse(event.m_generation, event.m_request, operation,
        event.m_status == NI_RPC_SUCCESS, event.m_body.empty() ? nullptr : event.m_body.data(),
        static_cast<uint32_t>(event.m_body.size()));
    observe(event.m_status, result);
    clearRequest();
    m_state.m_result = result;
    if (action != SPLITVIEWER_ACCOUNT_NONE)
    {
        m_state.m_completedAction = action;
    }
    copyIdentity();
    if (result == ACCOUNT_OK)
    {
        if (operation == ACCOUNT_QUERY_CHANNELS)
        {
            uint8_t bytes[8192];
            uint32_t size = 0;
            SplitViewerCoreAccountMessage message;
            if (m_account.copyResponse(bytes, sizeof(bytes), &size) == NI_OK && message.parse(bytes, size))
            {
                m_state.m_mathEnabled = message.number(ACCOUNT_FIELD_MATH_ENABLED) == 1;
            }
            NetInterface::wipe(bytes, sizeof(bytes));
        }
        if (operation == ACCOUNT_REFRESH_SESSION)
        {
            m_followUp = ACCOUNT_QUERY_CHANNELS;
        }
        if (operation == ACCOUNT_CREATE_MATH_ORDER || operation == ACCOUNT_REFRESH_QUESTION ||
            operation == ACCOUNT_ANSWER_QUESTION || operation == ACCOUNT_QUERY_ORDER)
        {
            copyOrder();
            if (m_state.m_orderFulfilled)
            {
                m_followUp = ACCOUNT_QUERY_STATE;
            }
        }
        if (operation == ACCOUNT_LOGOUT || operation == ACCOUNT_LOGIN_PASSWORD ||
            operation == ACCOUNT_REGISTER_PASSWORD || operation == ACCOUNT_CANCEL_ORDER)
        {
            clearOrder();
        }
    }
    m_hadIdentity = m_state.m_authenticated;
    m_state.m_busy = m_followUp != 0;
    m_refreshAt = now() + m_config.m_refreshIntervalMs;
    ++m_state.m_revision;
}

void SplitViewerCoreAccountSession::consume()
{
    std::shared_ptr<SplitViewerCoreAccountEvent> owned;
    // 每轮有界，持续生产也不能拖住运输poll与停止请求。
    for (uint32_t count = 0; count < m_config.m_maxEvents && m_events.pop(&owned); ++count)
    {
        m_eventCount.fetch_sub(1);
        const SplitViewerCoreAccountEvent& event = *owned;
        if (m_closing)
        {
            continue;
        }
        if (event.m_kind == 1)
        {
            if (event.m_generation <= m_generation)
            {
                continue;
            }
            // prepareGateway 延迟创建连接；真实 ready 后再绑定，重连沿用同一个客户端。
            if (!m_sender)
            {
                m_sender.reset(new AccountNetSenderAdapter<NetSender, NetSenderClient>(
                    NetSender::instance(), m_network.m_runtime->m_handle));
                const int32_t bound = m_sender->bind(m_account, prepared, this);
                if (bound != NI_OK)
                {
                    m_sender.reset();
                    m_network.close(bound);
                    invalidate();
                    continue;
                }
            }
            if (m_account.setConnection(event.m_generation) == ACCOUNT_OK)
            {
                m_generation = event.m_generation;
                m_state.m_connected = true;
                m_state.m_result = ACCOUNT_OK;
                m_followUp = m_hadIdentity ? ACCOUNT_REFRESH_SESSION : ACCOUNT_QUERY_CHANNELS;
                m_state.m_busy = true;
                ++m_state.m_revision;
            }
        }
        else if (event.m_kind == 2)
        {
            complete(event);
        }
        else if (event.m_kind == 3 && event.m_generation == m_generation)
        {
            const int32_t applied = m_account.applyEvent(event.m_generation, event.m_body.data(),
                static_cast<uint32_t>(event.m_body.size()));
            if (applied != ACCOUNT_OK)
            {
                continue;
            }
            // Account已保留独立认证等待；上层不能再取消它或丢掉原号
            const bool keepLogin = m_request != 0 && startsSession(m_operation);
            if (m_request != 0 && !keepLogin)
            {
                m_account.cancel(m_request);
                m_network.cancel(m_request);
                observe(NI_RPC_CANCELLED, ACCOUNT_CANCELLED);
                clearRequest();
            }
            m_followUp = 0;
            m_hadIdentity = false;
            copyIdentity();
            clearOrder();
            m_state.m_result = ACCOUNT_UNAUTHORIZED;
            m_state.m_busy = keepLogin;
            ++m_state.m_revision;
        }
        else if (event.m_kind == 4 && (m_generation == 0 || event.m_generation == m_generation))
        {
            invalidate();
        }
    }
}

void SplitViewerCoreAccountSession::poll()
{
    if (m_released)
    {
        return;
    }
    const uint64_t time = now();
    const int32_t running = m_network.poll();
    consume();
    const SplitViewerCoreGatewayState network = m_network.state();
    if (m_state.m_networkError != network.m_error || m_state.m_networkDetail != network.m_detail ||
        m_state.m_networkStopped != network.m_stopped)
    {
        ++m_state.m_revision;
    }
    m_state.m_networkError = network.m_error;
    m_state.m_networkDetail = network.m_detail;
    m_state.m_networkStopped = network.m_stopped;
    if (m_closing)
    {
        if (network.m_stopped)
        {
            m_account.uninit();
            m_sender.reset();
            m_released = m_network.uninit();
        }
        return;
    }
    // 首次准备超时后SDK已停止；曾经ready的连接由NetSender自行重连，保持原请求代次。
    if (!m_sender && m_generation == 0 && network.m_stopped &&
        (m_prepareAgainAt != 0 || network.m_error == NI_TIMEOUT || network.m_error == NI_NOT_FOUND ||
            network.m_error == NI_LIMIT_EXCEEDED || network.m_error == NI_INVALID_STATE))
    {
        if (m_prepareAgainAt == 0)
        {
            m_prepareAgainAt = time + m_config.m_prepareTimeoutMs;
        }
        else if (time >= m_prepareAgainAt && m_network.uninit())
        {
            m_prepareAgainAt = initNetwork() ? 0 : time + m_config.m_prepareTimeoutMs;
        }
        return;
    }
    if (m_overflow.exchange(false))
    {
        m_network.close(NI_LIMIT_EXCEEDED);
        invalidate();
    }
    else if (running != NI_READY && m_state.m_connected)
    {
        invalidate();
    }
    if (m_state.m_connected && m_request == 0)
    {
        if (m_followUp != 0)
        {
            const uint32_t operation = m_followUp;
            m_followUp = 0;
            begin(operation, std::vector<uint8_t>(), SPLITVIEWER_ACCOUNT_NONE);
        }
        else if (m_state.m_authenticated && time >= m_refreshAt)
        {
            m_refreshAt = time + m_config.m_refreshIntervalMs;
            begin(ACCOUNT_QUERY_STATE, std::vector<uint8_t>(), SPLITVIEWER_ACCOUNT_NONE);
        }
    }
    const uint64_t observedNow = now();
    const uint32_t age = m_observedAt == 0 || observedNow < m_observedAt ? 0 :
        static_cast<uint32_t>((observedNow - m_observedAt) / 1000);
    if (age != m_state.m_observedAgeSeconds)
    {
        m_state.m_observedAgeSeconds = age;
        ++m_state.m_revision;
    }
}

void SplitViewerCoreAccountSession::close()
{
    if (!m_closing)
    {
        m_closing = true;
        m_network.close();
        invalidate();
    }
}

bool SplitViewerCoreAccountSession::stopped() const
{
    return m_released;
}