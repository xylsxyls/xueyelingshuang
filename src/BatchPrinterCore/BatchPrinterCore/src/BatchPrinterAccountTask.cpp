#include "BatchPrinterAccountTask.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "BatchPrinterAccountNetworkHelper.h"
#include "CStringManager/CStringManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <cstring>
#include <cstdlib>
#include <cerrno>

BatchPrinterAccountTask::BatchPrinterAccountTask(const BatchPrinterCoreAccountConfig& config, Semaphore& wake) :
m_config(config), m_state(), m_displayVersion(0), m_pending(nullptr), m_admitted(false), m_consumedCommand(false), m_exit(false), m_done(false), m_wake(wake),
m_automaticGateway(false), m_lastConnectResult(NI_OK), m_prepared(false), m_running(false), m_draining(false), m_closing(false), m_warned(false), m_account(nullptr), m_network(nullptr),
m_events(config.m_callbackLimit, config.m_callbackBytes),
m_callbackFailed(false), m_hadIdentity(false), m_channelsKnown(false), m_networkGeneration(0), m_accountGeneration(0), m_request(0),
m_operation(0), m_followup(0)
{
    std::memset(&m_state, 0, sizeof(m_state));
    m_state.m_structSize = sizeof(m_state);
    m_state.m_result = ACCOUNT_UNAVAILABLE;
    if (m_closed.initializationResult().status != SEMAPHORE_OK) { throw std::bad_alloc(); }
    publishDisplay();
}

BatchPrinterAccountTask::~BatchPrinterAccountTask()
{
    delete m_pending.exchange(nullptr);
}

void BatchPrinterAccountTask::stopTask()
{
    m_exit.store(true);
    m_wake.trySignal();
}

bool BatchPrinterAccountTask::done() const
{
    return m_done.load();
}

uint32_t BatchPrinterAccountTask::pollMs() const
{
    return m_config.m_pollMs;
}

bool BatchPrinterAccountTask::usedAutomaticGateway() const
{
    return m_automaticGateway;
}

void BatchPrinterAccountTask::waitForClose()
{
    while (!done())
    {
        const SemaphoreResult waited = m_closed.waitResult(m_config.m_shutdownWarningMs);
        if (waited.status != SEMAPHORE_OK && waited.status != SEMAPHORE_TIMEOUT)
        {
            CSystem::sleepPrecise(m_config.m_pollMs);
        }
    }
}

void BatchPrinterAccountTask::snapshot(BatchPrinterCoreAccountSnapshot& value)
{
    copyDisplayState(value);
    if (value.m_connected && m_admitted.load()) { value.m_busy = 1; }
}

void BatchPrinterAccountTask::publishDisplay()
{
    const uint64_t version = m_displayVersion.load() + 1;
    const size_t index = version % 2;
    uint32_t words[SnapshotWords] = {};
    std::memcpy(words, &m_state, sizeof(m_state));
    for (size_t i = 0; i < SnapshotWords; ++i) { m_display[index][i].store(words[i]); }
    m_displayProofMs[index].store(std::chrono::duration_cast<std::chrono::milliseconds>(
        m_proofAt.time_since_epoch()).count());
    m_displayVersion.store(version);
}

void BatchPrinterAccountTask::copyDisplayState(BatchPrinterCoreAccountSnapshot& value) const
{
    uint32_t words[SnapshotWords];
    int64_t proofMs;
    uint64_t version;
    do
    {
        version = m_displayVersion.load();
        const size_t index = version % 2;
        for (size_t i = 0; i < SnapshotWords; ++i) { words[i] = m_display[index][i].load(); }
        proofMs = m_displayProofMs[index].load();
    } while (version != m_displayVersion.load());
    std::memcpy(&value, words, sizeof(value));
    if (value.m_serverUtc != 0)
    {
        const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        value.m_serverUtc += static_cast<uint64_t>((now - proofMs) / 1000);
    }
    if (m_exit.load() || !value.m_connected || value.m_sessionExpires <= value.m_serverUtc)
    {
        value.m_authenticated = 0;
    }
    if (!value.m_authenticated || value.m_vipUntil <= value.m_serverUtc)
    {
        value.m_vipLevel = 0;
    }
    if (m_exit.load())
    {
        value.m_connected = value.m_busy = 0;
    }
}

int32_t BatchPrinterAccountTask::submit(uint32_t action, const char* login, const char* password, const char* answer)
{
    BatchPrinterAccountCommand command;
    switch (action)
    {
    case BatchPrinterAccountLogin:
        command.m_operation = ACCOUNT_LOGIN_PASSWORD;
        break;
    case BatchPrinterAccountRegister:
        command.m_operation = ACCOUNT_REGISTER_PASSWORD;
        break;
    case BatchPrinterAccountRefresh:
        command.m_operation = ACCOUNT_QUERY_STATE;
        break;
    case BatchPrinterAccountRefreshSession:
        command.m_operation = ACCOUNT_REFRESH_SESSION;
        break;
    case BatchPrinterAccountLogout:
        command.m_operation = ACCOUNT_LOGOUT;
        break;
    case BatchPrinterAccountCreateQuestion:
        command.m_operation = ACCOUNT_CREATE_MATH_ORDER;
        break;
    case BatchPrinterAccountAnswer:
        command.m_operation = ACCOUNT_ANSWER_QUESTION;
        break;
    case BatchPrinterAccountQueryOrder:
        command.m_operation = ACCOUNT_QUERY_ORDER;
        break;
    default:
        return ACCOUNT_INVALID;
    }
    const bool signing = action == BatchPrinterAccountLogin || action == BatchPrinterAccountRegister;
    if (signing)
    {
        if (!login || !password || *login == 0 || *password == 0 ||
            std::strlen(login) >= sizeof(command.m_login) || std::strlen(password) >= sizeof(command.m_password))
        {
            return ACCOUNT_INVALID;
        }
        CStringManager::CopyToBuffer(login, command.m_login, sizeof(command.m_login));
        CStringManager::CopyToBuffer(password, command.m_password, sizeof(command.m_password));
    }
    if (action == BatchPrinterAccountAnswer)
    {
        if (!answer || std::strlen(answer) > 16 || *answer == 0)
        {
            return ACCOUNT_INVALID;
        }
        CStringManager::CopyToBuffer(answer, command.m_answer, sizeof(command.m_answer));
    }

    BatchPrinterCoreAccountSnapshot current;
    copyDisplayState(current);
    if (m_exit.load() || !current.m_connected)
    {
        return ACCOUNT_UNAVAILABLE;
    }
    if (current.m_busy || m_admitted.load())
    {
        return ACCOUNT_BUSY;
    }
    if (!signing && !current.m_authenticated)
    {
        return ACCOUNT_UNAUTHORIZED;
    }
    if ((action == BatchPrinterAccountCreateQuestion || action == BatchPrinterAccountAnswer) && !current.m_mathEnabled)
    {
        return ACCOUNT_CHANNEL_DISABLED;
    }
    command.m_revision = current.m_revision;
    std::unique_ptr<BatchPrinterAccountCommand> owned(new (std::nothrow) BatchPrinterAccountCommand(command));
    if (!owned) { return ACCOUNT_UNAVAILABLE; }
    bool idle = false;
    if (!m_admitted.compare_exchange_strong(idle, true)) { return ACCOUNT_BUSY; }
    m_pending.store(owned.release());
    m_wake.trySignal();
    return ACCOUNT_OK;
}

void BatchPrinterAccountTask::publish(int32_t resultCode, uint32_t operation)
{

    m_state.m_result = resultCode;
    m_state.m_operation = operation;
    m_state.m_busy = m_request != 0 || m_followup != 0;
    ++m_state.m_revision;
}

void BatchPrinterAccountTask::clearPending()
{
    m_request = 0;
}

void BatchPrinterAccountTask::finishRequest(uint32_t transportStatus, int32_t resultCode)
{
    if (m_request == 0)
    {
        return;
    }
    BatchPrinterCoreAccountRequestMetric metric = {};
    metric.m_structSize = sizeof(metric);
    metric.m_generation = m_accountGeneration;
    metric.m_requestId = m_request;
    metric.m_operation = m_operation;
    metric.m_transportStatus = transportStatus;
    metric.m_result = resultCode;
    const auto elapsed = std::chrono::steady_clock::now() - m_requestStartedAt;
    metric.m_elapsedUs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
    clearPending();
    if (m_config.m_requestObserver)
    {
        try
        {
            m_config.m_requestObserver(m_config.m_requestObserverContext, &metric);
        }
        catch (...)
        {
            LOGERROR("BatchPrinter account request observer threw an exception");
        }
    }
}

void BatchPrinterAccountTask::disconnected()
{
    if (m_account)
    {
        accountClientSetConnection(m_account, 0);
    }
    finishRequest(m_exit.load() ? NI_RPC_CANCELLED : NI_RPC_UNAVAILABLE,
                  m_exit.load() ? ACCOUNT_CANCELLED : ACCOUNT_UNAVAILABLE);
    m_followup = 0;
    m_channelsKnown = false;

    std::unique_ptr<BatchPrinterAccountCommand> discarded(m_pending.exchange(nullptr));
    if (discarded) { m_consumedCommand = true; }
    m_state.m_connected = m_state.m_authenticated = m_state.m_vipLevel = m_state.m_busy = m_state.m_mathEnabled = 0;
    m_state.m_result = ACCOUNT_UNAVAILABLE;
    ++m_state.m_revision;
}

void BatchPrinterAccountTask::enqueue(uint32_t kind, uint64_t generation, uint64_t request, uint32_t operation,
                                   uint32_t status, const uint8_t* bytes, uint32_t size)
{
    try
    {
        if (size > 8192 || (size != 0 && bytes == nullptr))
        {
            m_callbackFailed.store(true);
            m_wake.trySignal();
            return;
        }
        BatchPrinterAccountEvent event;
        event.m_kind = kind;
        event.m_generation = generation;
        event.m_request = request;
        event.m_operation = operation;
        event.m_status = status;
        if (size)
        {
            event.m_body.assign(bytes, bytes + size);
        }
        if (!m_events.push(event))
        {
            m_callbackFailed.store(true);
        }
        m_wake.trySignal();
    }
    catch (...)
    {
        m_callbackFailed.store(true);
        m_wake.trySignal();
    }
}

void BatchPrinterAccountTask::updateIdentity(bool freshProof)
{
    uint8_t bytes[8192];
    uint32_t size = 0;
    BatchPrinterAccountWire message;
    const bool parsed =
        accountClientCopyState(m_account, bytes, sizeof(bytes), &size) == NI_OK && message.parse(bytes, size);
    NetInterface::wipe(bytes, sizeof(bytes));
    if (!parsed || message.number(ACCOUNT_FIELD_PRODUCT) != PROJECT_BATCH_PRINTER)
    {

        m_state.m_authenticated = m_state.m_vipLevel = 0;
        return;
    }
    const uint64_t serverUtc = message.number(ACCOUNT_FIELD_SERVER_UTC);
    const uint64_t sessionExpires = message.number(ACCOUNT_FIELD_SESSION_EXPIRES);
    const uint64_t vipUntil = message.number(ACCOUNT_FIELD_VIP_UNTIL);
    const uint32_t vipLevel = static_cast<uint32_t>(message.number(ACCOUNT_FIELD_VIP_LEVEL));
    const bool identity = message.number(ACCOUNT_FIELD_AUTHENTICATED) == 1 &&
        message.number(ACCOUNT_FIELD_CONNECTED) == 1;
    const std::string user = message.text(ACCOUNT_FIELD_USER_ID);
    const std::string login = message.text(ACCOUNT_FIELD_LOGIN);
    // UID保留只表示SDK还有可在线复核的旧会话，不等同于当前认证。
    m_hadIdentity = !user.empty();

    if (freshProof || m_state.m_serverUtc == 0)
    {
        m_state.m_serverUtc = serverUtc;
        m_proofAt = std::chrono::steady_clock::now();
    }
    m_state.m_sessionExpires = sessionExpires;
    m_state.m_vipUntil = vipUntil;
    m_state.m_authenticated = identity && !user.empty() && sessionExpires > m_state.m_serverUtc;
    m_state.m_vipLevel = m_state.m_authenticated ? vipLevel : 0;
    CStringManager::CopyToBuffer(login, m_state.m_login, sizeof(m_state.m_login));
    ++m_state.m_revision;
}

void BatchPrinterAccountTask::updateResponse(uint32_t operation)
{
    uint8_t bytes[8192];
    uint32_t size = 0;
    BatchPrinterAccountWire message;
    const bool parsed =
        accountClientCopyResponse(m_account, bytes, sizeof(bytes), &size) == NI_OK && message.parse(bytes, size);
    NetInterface::wipe(bytes, sizeof(bytes));
    if (!parsed || message.number(ACCOUNT_FIELD_PRODUCT) != PROJECT_BATCH_PRINTER)
    {
        return;
    }
    if (operation == ACCOUNT_QUERY_CHANNELS)
    {
        const uint32_t enabled = static_cast<uint32_t>(message.number(ACCOUNT_FIELD_MATH_ENABLED));
        m_channelsKnown = true;

        m_state.m_mathEnabled = enabled;
    }
    if (operation == ACCOUNT_CREATE_MATH_ORDER || operation == ACCOUNT_QUERY_ORDER ||
        operation == ACCOUNT_ANSWER_QUESTION)
    {
        m_order = message.text(ACCOUNT_FIELD_ORDER_ID);
        m_questionId = message.text(ACCOUNT_FIELD_QUESTION_ID);
        const std::string question = message.text(ACCOUNT_FIELD_QUESTION);
        const uint64_t expires = message.number(ACCOUNT_FIELD_QUESTION_EXPIRES);
        const int32_t attempts = static_cast<int32_t>(message.number(ACCOUNT_FIELD_ATTEMPTS_LEFT));
        const int32_t state = static_cast<int32_t>(message.number(ACCOUNT_FIELD_ORDER_STATE));
        const uint64_t fulfilled = message.number(ACCOUNT_FIELD_FULFILLED_UNTIL);

        CStringManager::CopyToBuffer(m_order, m_state.m_orderId, sizeof(m_state.m_orderId));
        CStringManager::CopyToBuffer(question, m_state.m_question, sizeof(m_state.m_question));
        m_state.m_questionExpires = expires;
        m_state.m_attemptsLeft = attempts;
        m_state.m_orderState = state;
        m_state.m_fulfilledUntil = fulfilled;
    }
}

void BatchPrinterAccountTask::result(const BatchPrinterAccountEvent& event)
{
    if (event.m_generation != m_networkGeneration || event.m_request != m_request || event.m_operation != m_operation)
    {
        return;
    }
    const int32_t accepted = accountClientApplyResponse(
        m_account, m_accountGeneration, event.m_request, event.m_operation, event.m_status == NI_RPC_SUCCESS ? 1 : 0,
        event.m_body.empty() ? nullptr : event.m_body.data(), static_cast<uint32_t>(event.m_body.size()));
    finishRequest(event.m_status, accepted);
    if (accepted == ACCOUNT_OK)
    {
        updateResponse(event.m_operation);
        if (event.m_operation == ACCOUNT_LOGIN_PASSWORD || event.m_operation == ACCOUNT_REGISTER_PASSWORD)
        {
            // 首次渠道查询可能早于账号服务注册；新认证成功后重新取得权威渠道状态。
            m_followup = ACCOUNT_QUERY_CHANNELS;
        }
        if (event.m_operation == ACCOUNT_QUERY_CHANNELS && m_hadIdentity)
        {
            m_followup = ACCOUNT_REFRESH_SESSION;
        }
        if (event.m_operation == ACCOUNT_CREATE_MATH_ORDER)
        {
            m_createKey.clear();
        }
        if (event.m_operation == ACCOUNT_ANSWER_QUESTION || event.m_operation == ACCOUNT_QUERY_ORDER)
        {
            if (m_state.m_orderState == ACCOUNT_ORDER_FULFILLED)
            {
                m_followup = ACCOUNT_QUERY_STATE;
            }
        }
    }
    if (event.m_operation == ACCOUNT_ANSWER_QUESTION && accepted == ACCOUNT_ATTEMPTS_EXHAUSTED)
    {
        // SDK已验证产品与真实业务响应；次数耗尽是权威终态，不继续保留本地可答状态。

        m_state.m_orderState = ACCOUNT_ORDER_EXHAUSTED;
        m_state.m_attemptsLeft = 0;
    }
    const bool identity = event.m_operation == ACCOUNT_LOGIN_PASSWORD ||
                          event.m_operation == ACCOUNT_REGISTER_PASSWORD || event.m_operation == ACCOUNT_QUERY_STATE ||
                          event.m_operation == ACCOUNT_REFRESH_SESSION || event.m_operation == ACCOUNT_LOGOUT;
    // 任意请求的传输/解析失败都可能令SDK撤回在线证明，展示必须同步。
    updateIdentity(identity && accepted == ACCOUNT_OK);
    if (event.m_operation == ACCOUNT_LOGOUT && accepted == ACCOUNT_OK)
    {
        m_order.clear();
        m_questionId.clear();
        m_createKey.clear();

        m_state.m_question[0] = m_state.m_orderId[0] = 0;
        m_state.m_questionExpires = m_state.m_fulfilledUntil = 0;
    }
    publish(accepted, event.m_operation);
}

void BatchPrinterAccountTask::consumeEvents()
{
    for (uint32_t consumed = 0; consumed < m_config.m_callbackLimit && !m_exit.load(); ++consumed)
    {
        BatchPrinterAccountEvent event;
        if (!m_events.pop(event))
        {
            break;
        }
        if (event.m_kind == NI_HELLO_REPLY)
        {
            if (event.m_generation <= m_networkGeneration)
            {
                continue;
            }
            m_networkGeneration = event.m_generation;
            if (++m_accountGeneration == 0 || accountClientSetConnection(m_account, m_accountGeneration) != ACCOUNT_OK)
            {
                m_callbackFailed.store(true);
                return;
            }
            m_followup = ACCOUNT_QUERY_CHANNELS;
            m_channelsKnown = false;

            m_state.m_connected = m_state.m_busy = 1;
            m_state.m_authenticated = m_state.m_vipLevel = 0;
            ++m_state.m_revision;
        }
        else if (event.m_kind == NI_RESPONSE)
        {
            result(event);
        }
        else if (event.m_kind == NI_CANCEL && event.m_generation == m_networkGeneration)
        {
            LOGINFO("BatchPrinter account connection closed generation=%llu reason=%d detail=%d",
                event.m_generation, static_cast<int32_t>(event.m_status), static_cast<int32_t>(event.m_operation));
            disconnected();
        }
        else if (event.m_kind == NI_EVENT && event.m_generation == m_networkGeneration)
        {
            const int32_t applied = accountClientApplyEvent(m_account, m_accountGeneration,
                                                            event.m_body.empty() ? nullptr : event.m_body.data(),
                                                            static_cast<uint32_t>(event.m_body.size()));
            if (applied == ACCOUNT_OK)
            {
                // Account保留独立新登录；旧会话撤权不能取消已经提交的新认证。
                const bool newLogin = m_operation == ACCOUNT_LOGIN_PASSWORD ||
                                      m_operation == ACCOUNT_REGISTER_PASSWORD;
                if (m_request != 0 && !newLogin)
                {
                    accountClientCancel(m_account, m_request);
                    NetSender::instance().cancelRequest(m_network, m_request);
                    finishRequest(NI_RPC_CANCELLED, ACCOUNT_UNAUTHORIZED);
                }
                m_followup = 0;
                updateIdentity(false);
                publish(ACCOUNT_UNAUTHORIZED, ACCOUNT_EVENT_SESSION_REPLACED);
            }
        }
    }
}

void BatchPrinterAccountTask::begin(const BatchPrinterAccountCommand& command)
{
    BatchPrinterAccountWire parameters;
    bool valid = parameters.good();
    if (command.m_operation == ACCOUNT_LOGIN_PASSWORD || command.m_operation == ACCOUNT_REGISTER_PASSWORD)
    {
        valid = valid && parameters.text(ACCOUNT_FIELD_LOGIN, command.m_login) &&
                parameters.text(ACCOUNT_FIELD_PASSWORD, command.m_password);
        m_order.clear();
        m_questionId.clear();
        m_createKey.clear();

        m_state.m_orderId[0] = m_state.m_question[0] = 0;
        m_state.m_questionExpires = m_state.m_fulfilledUntil = 0;
    }
    else if (command.m_operation == ACCOUNT_CREATE_MATH_ORDER)
    {
        if (m_createKey.empty())
        {
            m_createKey = CSystem::uuid(0);
        }
        valid = valid && parameters.text(ACCOUNT_FIELD_IDEMPOTENCY_KEY, m_createKey);
    }
    else if (command.m_operation == ACCOUNT_ANSWER_QUESTION)
    {
        char* end = nullptr;
        errno = 0;
        const long answer = std::strtol(command.m_answer, &end, 10);
        valid = valid && end != command.m_answer && end != nullptr && *end == 0 && errno != ERANGE &&
                answer >= INT32_MIN && answer <= INT32_MAX && !m_order.empty() && !m_questionId.empty() &&
                parameters.text(ACCOUNT_FIELD_ORDER_ID, m_order) &&
                parameters.text(ACCOUNT_FIELD_QUESTION_ID, m_questionId) &&
                parameters.number(ACCOUNT_FIELD_ANSWER, static_cast<int32_t>(answer));
    }
    else if (command.m_operation == ACCOUNT_QUERY_ORDER)
    {
        valid = valid && !m_order.empty() && parameters.text(ACCOUNT_FIELD_ORDER_ID, m_order);
    }
    std::vector<uint8_t> body;
    int32_t rc = valid && parameters.encode(body) ? NI_OK : NI_INVALID_ARGUMENT;
    m_operation = command.m_operation;
    if (rc == NI_OK)
    {
        m_requestStartedAt = std::chrono::steady_clock::now();
        uint64_t request = 0;
        rc = accountClientRequest(m_account, m_operation, body.empty() ? nullptr : body.data(),
                                  static_cast<uint32_t>(body.size()), m_config.m_requestTimeoutMs, &request);
        // prepared必须已登记相同原号；异常契约不能留下无法匹配的等待。
        if (rc == NI_OK && (request == 0 || request != m_request))
        {
            accountClientCancel(m_account, request);
            NetSender::instance().cancelRequest(m_network, request);
            rc = NI_PROTOCOL_ERROR;
        }
    }
    if (!body.empty())
    {
        NetInterface::wipe(body.data(), static_cast<uint32_t>(body.size()));
    }
    m_refreshAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_config.m_refreshMs);
    if (rc != NI_OK)
    {
        // Account request已取消失败的预留与等待，业务层不重试或重复post。
        const int32_t resultCode = rc == NI_INVALID_ARGUMENT ? ACCOUNT_INVALID :
                                   (rc == NI_LIMIT_EXCEEDED ? ACCOUNT_BUSY :
                                    (rc == NI_CANCELLED ? ACCOUNT_CANCELLED : ACCOUNT_UNAVAILABLE));
        const uint32_t status = rc == NI_LIMIT_EXCEEDED ? NI_RPC_BUSY :
                                (rc == NI_CANCELLED ? NI_RPC_CANCELLED : NI_RPC_UNAVAILABLE);
        finishRequest(status, resultCode);
        publish(resultCode, m_operation);
    }
    else
    {

        m_state.m_busy = 1;
        ++m_state.m_revision;
    }
}

int32_t BatchPrinterAccountTask::bindSender()
{
    AccountSenderCallbacks sender = {};
    sender.structSize = sizeof(sender);
    sender.version = 1;
    sender.context = this;
    sender.preparedContext = this;
    sender.begin = [](void* context, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t* id) -> int32_t
    {
        BatchPrinterAccountTask* self = static_cast<BatchPrinterAccountTask*>(context);
        return id ? NetSender::instance().beginRequest(self->m_network, product, operation, timeout, *id) : NI_INVALID_ARGUMENT;
    };
    sender.post = [](void* context, uint64_t id, const uint8_t* bytes, uint32_t size) -> int32_t
    {
        return NetSender::instance().postRequest(static_cast<BatchPrinterAccountTask*>(context)->m_network, id, bytes, size);
    };
    sender.cancel = [](void* context, uint64_t id) -> int32_t
    {
        return NetSender::instance().cancelRequest(static_cast<BatchPrinterAccountTask*>(context)->m_network, id);
    };
    sender.prepared = [](void* context, uint64_t id, uint32_t operation) -> int32_t
    {
        BatchPrinterAccountTask* self = static_cast<BatchPrinterAccountTask*>(context);
        if (self->m_request != 0 || id == 0 || self->m_operation != operation)
        {
            return NI_INVALID_STATE;
        }
        self->m_request = id;
        return self->m_exit.load() ? NI_CANCELLED : NI_OK;
    };
    return accountClientBindSender(m_account, &sender);
}

void BatchPrinterAccountTask::advance()
{
    if (m_done.load())
    {
        return;
    }
    const uint64_t revision = m_state.m_revision;
    if (!m_exit.load())
    {
        try
        {
            pollSession();
        }
        catch (...)
        {
            publish(ACCOUNT_UNAVAILABLE, m_operation);
            m_exit.store(true);
        }
    }
    if (m_exit.load())
    {
        pollClose();
    }
    if (m_state.m_revision != revision) { publishDisplay(); }
    if (m_consumedCommand)
    {
        m_consumedCommand = false;
        m_admitted.store(false);
    }
}

void BatchPrinterAccountTask::pollSession()
{
    const auto now = std::chrono::steady_clock::now();
    if (!m_running && !m_draining && now < m_retryAt)
    {
        return;
    }
    if (!m_prepared)
    {
        if (!m_account && accountClientCreate(PROJECT_BATCH_PRINTER, &m_account) != ACCOUNT_OK)
        {
            m_exit.store(true);
            return;
        }
        const int32_t created = m_network ? NI_OK : NetSender::instance().createClient(m_network);
        const int32_t prepared = created == NI_OK ? NetSender::instance().prepareGateway(m_network) : created;
        if (prepared == NI_INVALID_STATE || prepared == NI_NO_MEMORY || prepared == NI_LIMIT_EXCEEDED)
        {
            m_retryAt = now + std::chrono::milliseconds(m_config.m_reconnectMs);
            return;
        }
        if (prepared != NI_OK || bindSender() != NI_OK)
        {
            m_exit.store(true);
            return;
        }
        m_prepared = true;
    }
    if (!m_running && !m_draining)
    {
        NetWorkClientOptions options = {};
        options.structSize = sizeof(options);
        options.version = 1;
        options.platform = m_config.m_platform;
        options.address = m_config.m_address[0] ? m_config.m_address : nullptr;
        options.port = m_config.m_port;
        options.capabilities = 7;
        options.maxRequests = 16;
        options.maxChunk = 65536;
        options.handshakeTimeoutMs = options.tls.handshakeTimeoutMs = 5000;
        std::memcpy(options.device, m_config.m_device, sizeof(options.device));
        m_automaticGateway = m_config.m_gatewayPid == 0 && BatchPrinterAccountNetworkHelper::desktop();
        const int32_t connected = BatchPrinterAccountNetworkHelper::connect(m_network, m_config, options, this);
        m_running = connected == NI_OK;
        if (!m_running && connected != m_lastConnectResult)
        {
            LOGWARNING("BatchPrinter gateway connect failed product=%u gatewayPid=%d status=%d",
                       static_cast<uint32_t>(PROJECT_BATCH_PRINTER), m_config.m_gatewayPid, connected);
        }
        m_lastConnectResult = connected;
        if (!m_running)
        {
            NetSender::instance().closeGateway(m_network, NI_CANCELLED);
            m_draining = true;
        }
    }
    const int32_t polled = NetSender::instance().pollGateway(m_network);
    consumeEvents();
    const bool callbackFailed = m_callbackFailed.exchange(false);
    if (polled != NI_READY || callbackFailed)
    {
        if (polled != NI_OK && !m_draining)
        {
            NetSender::instance().closeGateway(m_network, NI_CANCELLED);
        }
        if (m_running)
        {
            disconnected();
        }
        m_running = false;
        m_draining = polled != NI_OK;
        m_retryAt = now + std::chrono::milliseconds(m_config.m_reconnectMs);
        return;
    }
    BatchPrinterAccountCommand command;
    if (m_running && m_request == 0)
    {

        if (m_state.m_connected)
        {
            std::unique_ptr<BatchPrinterAccountCommand> submitted(m_pending.exchange(nullptr));
            if (submitted)
            {
                m_consumedCommand = true;
                if (submitted->m_revision != m_state.m_revision)
                {
                    publish(ACCOUNT_CONFLICT, submitted->m_operation);
                    return;
                }
                command = *submitted;
            }
            else if (m_followup != 0)
            {
                command.m_operation = m_followup;
                m_followup = 0;
            }
            else if (std::chrono::steady_clock::now() >= m_refreshAt)
            {
                // 只定期重查读接口；账号服务晚就绪时可恢复渠道，不重放写操作。
                command.m_operation = !m_channelsKnown ? ACCOUNT_QUERY_CHANNELS :
                    (m_hadIdentity ? ACCOUNT_QUERY_STATE : ACCOUNT_QUERY_CHANNELS);
            }
        }
    }
    if (command.m_operation != 0)
    {
        begin(command);
    }
}

void BatchPrinterAccountTask::pollClose()
{
    if (m_network)
    {
        if (!m_closing)
        {
            NetSender::instance().closeGateway(m_network, NI_CANCELLED);
            m_closing = true;
            m_warningAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_config.m_shutdownWarningMs);
        }
        const int32_t polled = NetSender::instance().pollGateway(m_network);
        if (polled != NI_OK || NetSender::instance().destroyClient(m_network) != NI_OK)
        {
            if (!m_warned && std::chrono::steady_clock::now() >= m_warningAt)
            {
                LOGERROR("BatchPrinter account shutdown not quiescent poll=%d", polled);
                m_warned = true;
            }
            return;
        }
        m_network = nullptr;
    }
    disconnected();
    if (m_account)
    {
        accountClientDestroy(m_account);
        m_account = nullptr;
    }
    m_events.clear();

    m_done.store(true);
    m_closed.trySignal(true, false);
}

void BatchPrinterAccountTask::onSessionReady(uint64_t generation, uint32_t, uint32_t)
{
    enqueue(NI_HELLO_REPLY, generation, 0, 0, 0, nullptr, 0);
}

void BatchPrinterAccountTask::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product,
    uint32_t type, uint32_t status, const uint8_t* data, uint32_t size)
{
    if (product == PROJECT_BATCH_PRINTER)
    {
        enqueue(NI_RESPONSE, generation, requestId, type, status, data, size);
    }
}

bool BatchPrinterAccountTask::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    if (frame.m_productId == PROJECT_BATCH_PRINTER && frame.m_kind == NI_EVENT &&
        frame.m_messageType == ACCOUNT_EVENT_SESSION_REPLACED)
    {
        enqueue(NI_EVENT, generation, 0, frame.m_messageType, 0, frame.m_payload, frame.m_payloadSize);
    }
    return true;
}

void BatchPrinterAccountTask::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    enqueue(NI_CANCEL, generation, 0, static_cast<uint32_t>(detail), static_cast<uint32_t>(reason), nullptr, 0);
}