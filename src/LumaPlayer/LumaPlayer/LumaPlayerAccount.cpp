#include "LumaPlayerHelper.h"
#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayerAccount.h"
#include "LumaPlayerAccountDevice.h"
#include "Config.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QUuid>
#include <QStandardPaths>
#include <cstring>

/** 通过正式NetInterface入口复制字段，跨模块不借用STL对象
@param [in] message 消息句柄，借用到返回
@param [in] field 文本字段编号
@param [in] text 待复制的UTF-8值
@return 字段设置是否成功
*/
static bool LumaAccountText(NetInterfaceMessageHandle message, uint32_t field, const std::string& text)
{
    return NetInterface::messageSetValue(message, 0, field, 4, reinterpret_cast<const uint8_t*>(text.data()),
        static_cast<uint32_t>(text.size())) == NI_OK;
}

/** 读取有界UTF-8字段，拒绝不匹配类型或过长值
@param [in] message 借用消息句柄
@param [in] field 字段编号
@return 文本副本，缺失或非法返回空串
*/
static std::string LumaAccountReadText(NetInterfaceMessageHandle message, uint32_t field)
{
    uint8_t bytes[512];
    uint32_t size = 0;
    int32_t type = 0;
    if (NetInterface::messageGetValue(message, 0, field, &type, bytes, sizeof(bytes), &size) != NI_OK || type != 4) { return std::string(); }
    return std::string(reinterpret_cast<const char*>(bytes), size);
}

/** 读取非负整数，拒绝负值或错误字段长度
@param [in] message 借用消息句柄
@param [in] field 字段编号
@return 无符号值，缺失或非法返回零
*/
static uint64_t LumaAccountReadNumber(NetInterfaceMessageHandle message, uint32_t field)
{
    uint8_t bytes[8] = {};
    uint32_t size = 0;
    int32_t type = 0;
    if (NetInterface::messageGetValue(message, 0, field, &type, bytes, sizeof(bytes), &size) != NI_OK ||
        !((type == 1 && size == 4) || (type == 2 && size == 8)) || (bytes[size - 1] & 0x80) != 0)
    {
        return 0;
    }
    uint64_t result = 0;
    for (uint32_t index = 0; index < size; ++index) { result |= static_cast<uint64_t>(bytes[index]) << (index * 8); }
    return result;
}

LumaPlayerAccountTask::LumaPlayerAccountTask() :
m_display(1),
m_displayValid(false),
m_userPending(false),
m_publishedRevision(0),
m_state(),
m_stop(false),
m_retryRequested(true),
m_network(nullptr),
m_account(nullptr),
m_request(0),
m_operation(0),
m_generation(0),
m_requestGeneration(0),
m_sampleEnd(0),
m_sampleRead(0),
m_notificationOverflow(false),
m_gatewayPid(g_config.m_accountGatewayPid),
m_hadIdentity(false),
m_serverUtc(0),
m_sessionUntil(0),
m_vipUntil(0)
{
    m_state.m_connecting = true;
    publishSnapshot();
}

LumaPlayerAccountState::LumaPlayerAccountState() :
m_connected(false),
m_generation(0),
m_connecting(false),
m_stopped(false),
m_networkResult(NI_OK),
m_networkDetail(0),
m_busy(false),
m_category(0),
m_level(0),
m_result(0),
m_revision(0),
m_mathEnabled(false),
m_orderState(ACCOUNT_ORDER_CANCELLED),
m_vipUntil(0),
m_fulfilledUntil(0)
{

}

LumaPlayerAccountState LumaPlayerAccountTask::snapshot()
{
    LumaPlayerAccountState state;
    const uint64_t revision = m_publishedRevision.load();
    std::shared_ptr<const LumaPlayerAccountState> view;
    if (m_displayValid.load() && m_display.get(0, view) && view)
    {
        state = *view;
        state.m_busy = state.m_busy || (state.m_connected && m_userPending.load());
        state.m_connecting = state.m_connecting || (!state.m_stopped && !state.m_connected && m_retryRequested.load());
    }
    state.m_revision = revision;
    return state;
}

uint64_t LumaPlayerAccountTask::revision() const
{
    return m_publishedRevision.load(std::memory_order_acquire);
}

void LumaPlayerAccountTask::publishSnapshot()
{
    m_state.m_generation = m_generation;
    m_displayValid.store(m_display.set(0, std::make_shared<const LumaPlayerAccountState>(m_state)));
    m_publishedRevision.fetch_add(1);
}

bool LumaPlayerAccountTask::submit(const LumaPlayerAccountCommand& command)
{
    const LumaPlayerAccountState state = snapshot();
    if (m_stop.load() || !state.m_connected || state.m_busy || command.m_login.size() > 128 ||
        command.m_password.size() > 128 || command.m_answer.size() > 16)
    {
        return false;
    }
    std::shared_ptr<LumaPlayerAccountCommand> entry(new LumaPlayerAccountCommand(command),
        [](LumaPlayerAccountCommand* value) {
            if (!value->m_password.empty())
            {
                NetInterface::wipe(reinterpret_cast<uint8_t*>(&value->m_password[0]), static_cast<uint32_t>(value->m_password.size()));
            }
            delete value;
        });
    entry->m_started = std::chrono::steady_clock::now();
    entry->m_generation = state.m_generation;
    if (m_userPending.exchange(true))
    {
        return false;
    }
    std::shared_ptr<const LumaPlayerAccountState> latest;
    if (m_stop.load() || !m_displayValid.load() || !m_display.get(0, latest) || !latest ||
        !latest->m_connected || latest->m_busy || latest->m_generation != state.m_generation ||
        m_incoming.tryPush(entry) != LockFreeQueueSuccess)
    {
        m_userPending.store(false);
        return false;
    }
    m_publishedRevision.fetch_add(1);
    m_wake.trySignal();
    return true;
}

void LumaPlayerAccountTask::stopTask()
{
    m_stop.store(true);
    m_wake.trySignal();
}

bool LumaPlayerAccountTask::retryConnection()
{
    const LumaPlayerAccountState state = snapshot();
    if (m_stop.load() || state.m_connected || state.m_connecting || m_retryRequested.exchange(true))
    {
        return false;
    }
    m_publishedRevision.fetch_add(1);
    m_wake.trySignal();
    return true;
}

void LumaPlayerAccountTask::publish(int32_t result)
{
    m_state.m_result = result;
    m_state.m_busy = m_request != 0 || !m_commands.empty();
    publishSnapshot();
}

void LumaPlayerAccountTask::wipePending()
{
    m_request = 0;
    m_requestGeneration = 0;
}

std::vector<LumaPlayerAccountSample> LumaPlayerAccountTask::takeRequestSamples()
{
    std::vector<LumaPlayerAccountSample> samples;
    const uint64_t end = m_sampleEnd.load();
    const uint64_t previous = m_sampleRead.exchange(end);
    for (uint64_t i = (std::max)(previous, end > 256 ? end - 256 : uint64_t(0)); i < end; ++i)
    {
        LumaPlayerAccountSample sample = {};
        if (m_samples.get(static_cast<unsigned>(i % 256), sample) && sample.m_sequence == i)
        {
            samples.push_back(sample);
        }
    }
    return samples;
}

void LumaPlayerAccountTask::measure(int32_t transport, int32_t result)
{
    LumaPlayerAccountSample sample = {};
    sample.m_id = m_request;
    sample.m_generation = m_requestGeneration;
    sample.m_operation = m_operation;
    sample.m_transport = transport;
    sample.m_result = result;
    sample.m_microseconds = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - m_requestStarted).count();
    sample.m_sequence = m_sampleEnd.load();
    if (m_samples.set(static_cast<unsigned>(sample.m_sequence % 256), sample))
    {
        m_sampleEnd.fetch_add(1);
    }
    LOGINFO("Account request op=%u generation=%s id=%s transport=%d result=%d elapsed_us=%s",
        sample.m_operation, std::to_string(sample.m_generation).c_str(), std::to_string(sample.m_id).c_str(),
        transport, result, std::to_string(sample.m_microseconds).c_str());
}

void LumaPlayerAccountTask::receive(uint32_t kind, uint64_t generation, uint64_t id, uint32_t operation,
    int32_t status, int32_t detail, const uint8_t* bytes, uint32_t size)
{
    if (size > 8192 || (size != 0 && bytes == nullptr) || m_notifications.size() >= 32)
    {
        m_notificationOverflow = true;
        return;
    }
    LumaPlayerAccountNotification item = {};
    item.m_kind = kind;
    item.m_generation = generation;
    item.m_id = id;
    item.m_operation = operation;
    item.m_status = status;
    item.m_detail = detail;
    if (size != 0)
    {
        item.m_bytes.assign(bytes, bytes + size);
    }
    m_notifications.push_back(std::move(item));
}

void LumaPlayerAccountTask::drainNotifications()
{
    while (!m_notifications.empty())
    {
        LumaPlayerAccountNotification item = std::move(m_notifications.front());
        m_notifications.pop_front();
        if (item.m_kind == 0)
        {
            ready(item.m_generation);
        }
        else if (item.m_kind == 1)
        {
            result(item.m_generation, item.m_id, item.m_operation, static_cast<uint32_t>(item.m_status),
                item.m_bytes.empty() ? nullptr : item.m_bytes.data(), static_cast<uint32_t>(item.m_bytes.size()));
        }
        else if (item.m_kind == 2 && item.m_generation == m_generation)
        {
            accountClientApplyEvent(m_account, item.m_generation, item.m_bytes.empty() ? nullptr : item.m_bytes.data(),
                static_cast<uint32_t>(item.m_bytes.size()));
            updateIdentity();
        }
        else if (item.m_kind == 3 && item.m_generation >= m_generation)
        {
            closed(item.m_status, item.m_detail);
        }
        NetInterface::wipe(item.m_bytes.empty() ? nullptr : item.m_bytes.data(), static_cast<uint32_t>(item.m_bytes.size()));
    }
    if (m_notificationOverflow)
    {
        m_notificationOverflow = false;
        NetSender::instance().closeGateway(m_network, NI_LIMIT_EXCEEDED);
        closed(NI_LIMIT_EXCEEDED);
    }
}

void LumaPlayerAccountTask::ready(uint64_t generation)
{
    if (generation == 0 || generation <= m_generation || accountClientSetConnection(m_account, generation) != ACCOUNT_OK)
    {
        NetSender::instance().closeGateway(m_network, NI_INVALID_STATE);
        return;
    }
    m_generation = generation;
    {
        m_state.m_connected = true;
        m_state.m_connecting = false;
        m_state.m_networkResult = NI_OK;
        m_state.m_networkDetail = 0;
        m_state.m_result = ACCOUNT_OK;
        m_state.m_busy = true;
        LumaPlayerAccountCommand command = {};
        command.m_operation = m_hadIdentity ? ACCOUNT_REFRESH_SESSION : ACCOUNT_QUERY_CHANNELS;
        m_commands.push_front(command);
        if (m_hadIdentity)
        {
            LumaPlayerAccountCommand channels = {};
            channels.m_operation = ACCOUNT_QUERY_CHANNELS;
            m_commands.push_back(channels);
        }
        publishSnapshot();
    }
    LOGINFO("Account service ready generation=%s product=101", std::to_string(generation).c_str());
}

void LumaPlayerAccountTask::closed(int32_t reason, int32_t detail)
{
    if (m_request != 0)
    {
        measure(reason == NI_OK ? NI_RPC_CANCELLED : NI_RPC_UNAVAILABLE, ACCOUNT_UNAVAILABLE);
    }
    if (m_account) { accountClientSetConnection(m_account, 0); }
    wipePending();
    for (auto& command : m_commands)
    {
        if (!command.m_password.empty()) { NetInterface::wipe(reinterpret_cast<uint8_t*>(&command.m_password[0]), static_cast<uint32_t>(command.m_password.size())); }
    }
    std::shared_ptr<LumaPlayerAccountCommand> abandoned;
    if (m_incoming.pop(&abandoned))
    {
        m_userPending.store(false);
    }
    m_commands.clear();
    m_state.m_connected = false;
    m_state.m_stopped = m_stop.load();
    m_state.m_connecting = !m_state.m_stopped;
    m_state.m_networkResult = reason;
    m_state.m_networkDetail = detail;
    m_state.m_busy = false;
    m_state.m_category = 0;
    m_state.m_level = 0;
    m_state.m_mathEnabled = false;
    m_state.m_orderState = ACCOUNT_ORDER_CANCELLED;
    m_state.m_vipUntil = 0;
    m_state.m_fulfilledUntil = 0;
    m_state.m_question.clear();
    m_order.clear();
    m_questionId.clear();
    m_state.m_result = ACCOUNT_UNAVAILABLE;
    publishSnapshot();
}

void LumaPlayerAccountTask::updateIdentity()
{
    uint8_t bytes[8192];
    uint32_t size = 0;
    NetInterfaceMessageHandle message = nullptr;
    if (accountClientCopyState(m_account, bytes, sizeof(bytes), &size) != NI_OK ||
        NetInterface::messageCreate(&message) != NI_OK) { return; }
    if (NetInterface::messageParse(message, bytes, size) == NI_OK)
    {
        const uint64_t serverUtc = LumaAccountReadNumber(message, ACCOUNT_FIELD_SERVER_UTC);
        // Account快照保留上次认证时间；订单、错误答复及过期事件不提供新的校时依据。
        if (serverUtc != m_serverUtc)
        {
            m_serverUtc = serverUtc;
            m_proofAt = std::chrono::steady_clock::now();
            m_refreshAt = m_proofAt + std::chrono::seconds(10);
        }
        m_sessionUntil = LumaAccountReadNumber(message, ACCOUNT_FIELD_SESSION_EXPIRES);
        m_vipUntil = LumaAccountReadNumber(message, ACCOUNT_FIELD_VIP_UNTIL);
        const uint64_t now = currentServerUtc();
        const std::string login = LumaAccountReadText(message, ACCOUNT_FIELD_LOGIN);
        const bool changedUser = m_state.m_login != login;
        m_state.m_login = login;
        const bool valid = LumaAccountReadNumber(message, ACCOUNT_FIELD_AUTHENTICATED) == 1 &&
            !LumaAccountReadText(message, ACCOUNT_FIELD_USER_ID).empty() && m_sessionUntil > now;
        m_state.m_level = valid && m_vipUntil > now ?
            static_cast<uint32_t>(LumaAccountReadNumber(message, ACCOUNT_FIELD_VIP_LEVEL)) : 0;
        m_state.m_vipUntil = valid ? m_vipUntil : 0;
        m_state.m_category = !valid ? 0 : m_state.m_level > 0 ? 2 : 1;
        if (!valid || changedUser)
        {
            m_state.m_question.clear();
            m_state.m_orderState = ACCOUNT_ORDER_CANCELLED;
            m_state.m_fulfilledUntil = 0;
            m_order.clear();
            m_questionId.clear();
        }
        m_hadIdentity = valid;
        publishSnapshot();
    }
    NetInterface::messageDestroy(message);
    NetInterface::wipe(bytes, sizeof(bytes));
}

uint64_t LumaPlayerAccountTask::currentServerUtc() const
{
    const int64_t elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now() - m_proofAt).count();
    const uint64_t seconds = elapsed > 0 ? static_cast<uint64_t>(elapsed) : 0;
    return seconds > UINT64_MAX - m_serverUtc ? UINT64_MAX : m_serverUtc + seconds;
}

void LumaPlayerAccountTask::result(uint64_t generation, uint64_t id, uint32_t operation, uint32_t status,
    const uint8_t* bytes, uint32_t size)
{
    if (id != m_request || operation != m_operation || generation != m_requestGeneration) { return; }
    // RPC success is zero in the public C callback contract; AccountResult is checked separately.
    const int32_t accepted = accountClientApplyResponse(m_account, generation, id, operation, status == NI_RPC_SUCCESS ? 1 : 0, bytes, size);
    measure(static_cast<int32_t>(status), accepted);
    wipePending();
    updateIdentity();
    if (accepted == ACCOUNT_OK && (operation == ACCOUNT_QUERY_CHANNELS || operation == ACCOUNT_CREATE_MATH_ORDER || operation == ACCOUNT_REFRESH_QUESTION ||
        operation == ACCOUNT_ANSWER_QUESTION || operation == ACCOUNT_QUERY_ORDER || operation == ACCOUNT_CANCEL_ORDER))
    {
        uint8_t response[8192];
        uint32_t length = 0;
        NetInterfaceMessageHandle message = nullptr;
        if (accountClientCopyResponse(m_account, response, sizeof(response), &length) == NI_OK && NetInterface::messageCreate(&message) == NI_OK)
        {
            if (NetInterface::messageParse(message, response, length) == NI_OK)
            {
                if (operation == ACCOUNT_QUERY_CHANNELS)
                {
                    m_state.m_mathEnabled = LumaAccountReadNumber(message, ACCOUNT_FIELD_MATH_ENABLED) == 1;
                }
                else
                {
                    m_order = LumaAccountReadText(message, ACCOUNT_FIELD_ORDER_ID);
                    m_questionId = LumaAccountReadText(message, ACCOUNT_FIELD_QUESTION_ID);
                    m_state.m_question = LumaAccountReadText(message, ACCOUNT_FIELD_QUESTION);
                    m_state.m_orderState = static_cast<int32_t>(LumaAccountReadNumber(message, ACCOUNT_FIELD_ORDER_STATE));
                    m_state.m_fulfilledUntil = LumaAccountReadNumber(message, ACCOUNT_FIELD_FULFILLED_UNTIL);
                }
            }
            NetInterface::messageDestroy(message);
        }
        NetInterface::wipe(response, sizeof(response));
    }
    if (accepted == ACCOUNT_OK && operation == ACCOUNT_ANSWER_QUESTION)
    {
        LumaPlayerAccountCommand command = {};
        command.m_operation = ACCOUNT_QUERY_STATE;
        m_commands.push_back(command);
    }
    publish(accepted);
}

void LumaPlayerAccountTask::begin(const LumaPlayerAccountCommand& command)
{
    m_operation = command.m_operation;
    m_requestStarted = command.m_started == std::chrono::steady_clock::time_point() ?
        std::chrono::steady_clock::now() : command.m_started;
    NetInterfaceMessageHandle message = nullptr;
    uint8_t parameters[8192];
    uint32_t size = 0;
    int32_t result = NetInterface::messageCreate(&message);
    if (result == NI_OK)
    {
        bool valid = true;
        if (command.m_operation == ACCOUNT_REGISTER_PASSWORD || command.m_operation == ACCOUNT_LOGIN_PASSWORD)
        {
            valid = LumaAccountText(message, ACCOUNT_FIELD_LOGIN, command.m_login) && LumaAccountText(message, ACCOUNT_FIELD_PASSWORD, command.m_password);
        }
        else if (command.m_operation == ACCOUNT_CREATE_MATH_ORDER)
        {
            valid = LumaAccountText(message, ACCOUNT_FIELD_IDEMPOTENCY_KEY, QUuid::createUuid().toString().remove('{').remove('}').remove('-').toStdString());
        }
        else if (command.m_operation == ACCOUNT_ANSWER_QUESTION)
        {
            bool ok = false;
            const int32_t answer = QString::fromStdString(command.m_answer).toInt(&ok);
            uint8_t number[4];
            for (uint32_t index = 0; index < 4; ++index) { number[index] = static_cast<uint8_t>(static_cast<uint32_t>(answer) >> (index * 8)); }
            valid = ok && !m_order.empty() && !m_questionId.empty() && LumaAccountText(message, ACCOUNT_FIELD_ORDER_ID, m_order) &&
                LumaAccountText(message, ACCOUNT_FIELD_QUESTION_ID, m_questionId) &&
                NetInterface::messageSetValue(message, 0, ACCOUNT_FIELD_ANSWER, 1, number, sizeof(number)) == NI_OK;
        }
        else if (command.m_operation == ACCOUNT_QUERY_ORDER || command.m_operation == ACCOUNT_CANCEL_ORDER || command.m_operation == ACCOUNT_REFRESH_QUESTION)
        {
            valid = !m_order.empty() && LumaAccountText(message, ACCOUNT_FIELD_ORDER_ID, m_order);
        }
        result = valid ? NetInterface::messageEncode(message, parameters, sizeof(parameters), &size) : NI_INVALID_ARGUMENT;
        NetInterface::messageDestroy(message);
    }
    if (result == NI_OK)
    {
        uint64_t id = 0;
        result = accountClientRequest(m_account, m_operation, parameters, size, 10000, &id);
    }
    NetInterface::wipe(parameters, sizeof(parameters));
    if (result != NI_OK)
    {
        measure(result, result == NI_INVALID_ARGUMENT ? ACCOUNT_INVALID : ACCOUNT_UNAVAILABLE);
        wipePending();
        publish(result == NI_INVALID_ARGUMENT ? ACCOUNT_INVALID : ACCOUNT_UNAVAILABLE);
    }
}

void LumaPlayerAccountTask::onSessionReady(uint64_t generation, uint32_t, uint32_t)
{
    receive(0, generation, 0, 0, 0, 0, nullptr, 0);
}

void LumaPlayerAccountTask::onSessionResult(uint64_t generation, uint64_t id, uint32_t product,
    uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    if (product == PROJECT_LUMA_PLAYER)
    {
        receive(1, generation, id, operation, static_cast<int32_t>(status), 0, bytes, size);
    }
}

bool LumaPlayerAccountTask::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    if (frame.m_productId == PROJECT_LUMA_PLAYER && frame.m_kind == NI_EVENT &&
        frame.m_messageType == ACCOUNT_EVENT_SESSION_REPLACED)
    {
        receive(2, generation, 0, frame.m_messageType, 0, 0, frame.m_payload, frame.m_payloadSize);
    }
    return true;
}

void LumaPlayerAccountTask::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    receive(3, generation, 0, 0, reason, detail, nullptr, 0);
}

void LumaPlayerAccountTask::doTask()
{
    NetExecution execution;
    NetExecutionScope hostScope(execution);
    NetSenderExecutionScope executionScope(execution);
    const int32_t configured = NetSender::configureWorkers(1);
    if (m_stop.load() || execution.status() != NI_OK || configured != NI_OK)
    {
        stopTask();
        closed(configured != NI_OK ? configured : execution.status());
        return;
    }
    bool usesSharedGateway = false;
    int32_t lastControlError = NI_OK;
    try
    {
        NetSenderGatewayOptions gatewayOptions = {};
        NetWorkClientOptions& options = gatewayOptions.m_network;
        options.structSize = sizeof(options);
        options.version = 1;
        options.platform = 1; // 所有桌面系统使用同一设备类别。
        options.capabilities = 7;
        options.maxRequests = 16;
        options.maxChunk = 65536;
        options.handshakeTimeoutMs = 5000;
        options.tls.handshakeTimeoutMs = 5000;
        const QString deviceRoot = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        const QString devicePath = !g_config.m_accountDeviceFile.isEmpty() ? g_config.m_accountDeviceFile :
            deviceRoot.isEmpty() ? QString() : deviceRoot + QStringLiteral("/xyls/LumaPlayer/account-device.ini");
        if (!LumaPlayerAccountDevice::load(devicePath, options.device))
        {
            stopTask();
            closed(NI_INVALID_STATE);
            return;
        }
        bool running = false;
        bool controlPending = false;
        while (!m_stop.load())
        {
            execution.begin();
            if (!running && m_retryRequested.exchange(false))
            {
                {
                    m_state.m_connecting = true;
                    m_state.m_networkResult = NI_OK;
                    m_state.m_networkDetail = 0;
                    publishSnapshot();
                }
                int32_t started = m_account ? ACCOUNT_OK : accountClientCreate(PROJECT_LUMA_PLAYER, &m_account);
                if (started == ACCOUNT_OK)
                {
                    started = m_network ? NI_OK : NetSender::instance().createClient(m_network);
                }
                if (started == NI_OK)
                {
                    AccountSenderCallbacks sender = {};
                    sender.structSize = sizeof(sender);
                    sender.version = 1;
                    sender.context = sender.preparedContext = this;
                    // begin借用本Task，在网络owner内预留请求；id输出原请求号，返回网络结果码。
                    sender.begin = [](void* context, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t* id) -> int32_t
                    {
                        return id == nullptr ? NI_INVALID_ARGUMENT : NetSender::instance().beginRequest(
                            static_cast<LumaPlayerAccountTask*>(context)->m_network, product, operation, timeout, *id);
                    };
                    // post仅借用正文至返回；调用网络门面返回是否接纳，不表示账户业务成功。
                    sender.post = [](void* context, uint64_t id, const uint8_t* bytes, uint32_t size) -> int32_t
                    {
                        return NetSender::instance().postRequest(static_cast<LumaPlayerAccountTask*>(context)->m_network, id, bytes, size);
                    };
                    // cancel使用原请求号，返回取消意图的投递状态。
                    sender.cancel = [](void* context, uint64_t id) -> int32_t
                    {
                        return NetSender::instance().cancelRequest(static_cast<LumaPlayerAccountTask*>(context)->m_network, id);
                    };
                    // prepared在发送之前记录原号/操作/代次，失败禁止开始第二个在途请求。
                    sender.prepared = [](void* context, uint64_t id, uint32_t operation) -> int32_t
                    {
                        LumaPlayerAccountTask* task = static_cast<LumaPlayerAccountTask*>(context);
                        if (task->m_request != 0 || task->m_generation == 0)
                        {
                            return NI_INVALID_STATE;
                        }
                        task->m_request = id;
                        task->m_operation = operation;
                        task->m_requestGeneration = task->m_generation;
                        return NI_OK;
                    };
                    started = accountClientBindSender(m_account, &sender);
                }
                if (started == NI_OK)
                {
                    started = NetSender::instance().prepareGatewayWithMemoryProfile(m_network);
                    if (started == NI_OK && m_gatewayPid != 0)
                    {
                        started = NetSender::backend().configureGateway(m_network, m_gatewayPid);
                    }
                    else if (started == NI_OK)
                    {
                        // 显式登记支持本进程解绑后再次进入。账户命令仍等会话就绪才发送。
                        usesSharedGateway = true;
                        controlPending = true;
                        started = NetSender::instance().controlGateway(NET_SENDER_GATEWAY_START);
                    }
                    if (started == NI_OK)
                    {
                        started = NetSender::instance().connectServiceGateway(m_network, PROJECT_LUMA_PLAYER, gatewayOptions, this);
                    }
                }
                running = started == NI_OK;
                LOGINFO("Account service connection start product=101 gatewayPid=%d result=%d", m_gatewayPid, started);
                if (!running)
                {
                    closed(started);
                    m_state.m_connecting = false;
                    publishSnapshot();
                }
            }
            if (running)
            {
                const int32_t polled = NetSender::instance().pollGateway(m_network);
                drainNotifications();
                if (polled != NI_READY)
                {
                    const LumaPlayerAccountState state = snapshot();
                    const int32_t reason = state.m_networkResult != NI_OK ? state.m_networkResult :
                        polled < 0 ? polled : NI_TIMEOUT;
                    closed(reason, state.m_networkDetail);
                    running = false;
                    {
                        m_state.m_connecting = false;
                        publishSnapshot();
                    }
                    LOGWARNING("Account service connection stopped reason=%d detail=%d; manual retry available",
                        reason, state.m_networkDetail);
                }
            }
            if (!running || controlPending)
            {
                const int32_t control = NetSender::instance().pollGatewayControl();
                controlPending = control != NI_OK;
                if (control < NI_OK && control != lastControlError)
                {
                    LOGWARNING("Account gateway lifecycle result=%d", control);
                }
                lastControlError = control;
            }
            if (!running)
            {
                m_wake.waitResult(20);
                continue;
            }
            LumaPlayerAccountCommand command = {};
            {
                if (m_request == 0 && m_state.m_connected)
                {
                    if (!m_commands.empty()) { command = std::move(m_commands.front()); m_commands.pop_front(); }
                    else if (m_userPending.load())
                    {
                        std::shared_ptr<LumaPlayerAccountCommand> item;
                        if (m_incoming.pop(&item))
                        {
                            if (item->m_generation == m_generation)
                            {
                                command = std::move(*item);
                                m_state.m_busy = true;
                                publishSnapshot();
                            }
                            m_userPending.store(false);
                            m_publishedRevision.fetch_add(1);
                        }
                    }
                    else if (m_hadIdentity && std::chrono::steady_clock::now() >= m_refreshAt)
                    {
                        command.m_operation = ACCOUNT_QUERY_STATE;
                        m_refreshAt = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                    }
                }
            }
            if (command.m_operation != 0)
            {
                begin(command);
                if (!command.m_password.empty()) { NetInterface::wipe(reinterpret_cast<uint8_t*>(&command.m_password[0]), static_cast<uint32_t>(command.m_password.size())); }
            }
            if (m_hadIdentity)
            {
                const uint64_t now = currentServerUtc();
                if (m_state.m_connected && m_state.m_category != 0 && now >= m_sessionUntil)
                {
                    m_state.m_category = 0;
                    m_state.m_level = 0;
                    m_state.m_vipUntil = 0;
                    m_state.m_question.clear();
                    m_state.m_orderState = ACCOUNT_ORDER_CANCELLED;
                    publishSnapshot();
                }
                else if (m_state.m_category == 2 && now >= m_vipUntil)
                {
                    m_state.m_category = 1;
                    m_state.m_level = 0;
                    m_state.m_vipUntil = 0;
                    publishSnapshot();
                }
            }
            m_wake.waitResult(execution.remainingWaitMs(5));
        }
    }
    catch (...) { publish(ACCOUNT_UNAVAILABLE); }
    stopTask();
    if (m_network)
    {
        NetSender::instance().closeGateway(m_network, 0);
        NetSender::instance().uninitGateway(m_network);
        // 专用账号Task已结束业务循环；在生命周期收尾保活回调上下文直至真实停止。
        for (;;)
        {
            execution.begin();
            const int32_t polled = NetSender::instance().pollGateway(m_network);
            drainNotifications();
            if (polled == NI_OK && NetSender::instance().destroyClient(m_network) == NI_OK)
            {
                break;
            }
            CSystem::sleepPrecise(1);
        }
        m_network = nullptr;
    }
    for (;;)
    {
        const int32_t control = NetSender::instance().pollGatewayControl();
        if (control == NI_OK)
        {
            break;
        }
        if (control < NI_OK && control != lastControlError)
        {
            LOGWARNING("Account gateway cleanup pending, result=%d", control);
            lastControlError = control;
        }
        CSystem::sleepPrecise(control == NI_READY ? 1 : 20);
    }
    if (usesSharedGateway)
    {
        // 归还本业务进程的登记，其他窗口和应用仍可复用常驻网关。
        int32_t detached;
        do
        {
            detached = NetSender::instance().controlGateway(NET_SENDER_GATEWAY_DETACH);
            if (detached == NI_LIMIT_EXCEEDED)
            {
                CSystem::sleepPrecise(20);
            }
        } while (detached == NI_LIMIT_EXCEEDED);
        if (detached != NI_OK)
        {
            LOGWARNING("Account gateway detach failed result=%d", detached);
        }
    }
    closed();
    accountClientDestroy(m_account); m_account = nullptr;
}

LumaPlayerAccountSession::LumaPlayerAccountSession() :
m_thread(0),
m_task(new LumaPlayerAccountTask())
{
    m_thread = CTaskThreadManager::instance().init();
    auto executor = CTaskThreadManager::instance().getThreadInterface(m_thread);
    if (executor)
    {
        if (!executor->tryPostTaskResult(m_task).m_committed)
        {
            m_task->stopTask();
            m_task->closed(NI_LIMIT_EXCEEDED);
        }
    }
    else
    {
        m_task->stopTask();
        m_task->closed(NI_NO_MEMORY);
    }
}

LumaPlayerAccountSession::~LumaPlayerAccountSession()
{
    m_task->stopTask();
    if (m_thread != 0)
    {
        LumaPlayerHelper::retireTaskThread(m_thread);
    }
}

std::shared_ptr<LumaPlayerAccountTask> LumaPlayerAccountSession::task() const
{
    return m_task;
}
