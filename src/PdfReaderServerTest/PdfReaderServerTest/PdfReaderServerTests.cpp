#include "PdfReaderServerTests.h"
#include "PdfReaderServerTestGateTask.h"
#include "PdfReaderServerTestClient.h"
#include "PdfReaderGatewayTests.h"
#include "PdfReaderAccountSenderTest.h"
#include "../../PdfReaderServer/PdfReaderServer/PdfReaderServerDispatcher.h"
#include "../../PdfReaderServer/PdfReaderServer/PdfReaderServerHelper.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <stdexcept>
#include <sstream>
#include <cstdio>
#include <algorithm>
#include <chrono>
#include "../../PdfReaderServer/PdfReaderServer/PdfReaderServerSignal.h"

void PdfReaderServerTests::require(bool value, const char* message)
{
    if (!value)
    {
        throw std::runtime_error(message);
    }
}

void PdfReaderServerTests::parameters()
{
    uint32_t value = 7;
    require(PdfReaderServerHelper::number("0", 9, value) && value == 0, "zero CLI value");
    require(PdfReaderServerHelper::number("2147483647", INT32_MAX, value) && value == INT32_MAX, "max PID");
    require(!PdfReaderServerHelper::number("2147483648", INT32_MAX, value) &&
                !PdfReaderServerHelper::number("-1", INT32_MAX, value) &&
                !PdfReaderServerHelper::number("1x", INT32_MAX, value),
            "invalid CLI rejected");
    PdfReaderServerConfig config;
    require(!PdfReaderServerHelper::arguments(std::vector<std::string>(1, "--unknown=1"), config), "unknown option");
    require(config.m_workerCount == 2 && config.m_channels == 128 && PROJECT_PDF_READER == 103, "server defaults");
    ProcessWorkConfig ipc;
    const int32_t blocks = config.m_lowMemory ? 4 : 16;
    const int64_t queueMiB = config.m_lowMemory ? 2 : 4;
    require(config.configureIpc(ipc) && config.m_ipcBlocks == blocks &&
            config.m_ipcGrowthRounds == 7 && config.m_ipcIdleSeconds == 60 &&
            ipc.m_receiveMemory.receivePayloadLimit(kNetSenderLocalReceiveBytes) == kNetSenderLocalReceiveBytes - 12 &&
            ipc.m_receiveMemory.m_localQueueBytes == queueMiB * 1024 * 1024 &&
            ipc.m_receiveMemory.m_receiveBatchMaximumBytes == queueMiB * 1024 * 1024 &&
            ipc.m_sendMappingReserveBytes == (config.m_lowMemory ? 200ULL : 128ULL) * 1024 * 1024 &&
            ipc.m_sendMappingReservePercent == (config.m_lowMemory ? 0u : 10u),
            "bounded IPC growth must retain full NetSender payload and system reserve");
    PdfReaderServerState state(config);
    std::vector<PdfReaderServerPacket> fullFrames(config.m_maxPending);
    const uint32_t fit = config.m_maxPendingBytes / config.m_maxFrameBytes;
    require(fit > 0 && fit < fullFrames.size(), "byte limit reachable before slot limit");
    for (uint32_t i = 0; i < fit; ++i)
    {
        fullFrames[i].m_bytes.resize(config.m_maxFrameBytes);
        require(state.reserve(fullFrames[i]), "maximum-size frames within byte limit");
    }
    fullFrames[fit].m_bytes.resize(config.m_maxFrameBytes);
    require(!state.reserve(fullFrames[fit]), "excess frame applies backpressure");
    state.release(fullFrames[0]);
    require(state.reserve(fullFrames[fit]), "released bytes allow retry of a full-size frame");
    for (uint32_t i = 1; i <= fit; ++i) { state.release(fullFrames[i]); }
}

void PdfReaderServerTests::dispatch()
{
    const int32_t initial = CTaskThreadManager::instance().count();
    PdfReaderServerConfig config;
    config.m_workerCount = 2;
    config.m_maxPending = 2;
    PdfReaderServerDispatcher dispatcher(config);
    std::shared_ptr<PdfReaderServerTestGateTask> gate(new PdfReaderServerTestGateTask);
    try
    {
        require(dispatcher.init(), "worker dispatcher initialized");
        {
            auto executor = CTaskThreadManager::instance().getThreadInterface(dispatcher.workerId(0));
            require(executor != nullptr, "first worker exists");
            require(executor->postTaskResult(gate, 1).m_committed, "controlled slow task admitted");
        }
        require(gate->m_entered.wait(2000), "controlled slow task entered");
        std::vector<uint8_t> wire(19);
        uint32_t required = 0;
        const uint8_t body[] = {1, 2, 3};
        require(NetInterfaceRpc::encode(NI_REQUEST, 1000, 0, body, sizeof(body), wire.data(),
                                        static_cast<uint32_t>(wire.size()), required) == NI_OK,
                "RPC fixture");
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_REQUEST;
        frame.m_productId = PROJECT_PDF_READER;
        frame.m_messageType = ACCOUNT_QUERY_STATE;
        frame.m_requestId = 11;
        frame.m_payload = wire.data();
        frame.m_payloadSize = required;
        NetInterfaceOrigin origin = {};
        origin.m_endpoint = 1;
        origin.m_platform = 1;
        origin.m_device[0] = 1;
        require(dispatcher.post(frame, origin), "first callback admitted without waiting for slow worker");
        frame.m_requestId = 12;
        require(dispatcher.post(frame, origin), "independent callback admitted");
        frame.m_requestId = 13;
        require(!dispatcher.post(frame, origin), "strict pending budget");
        std::fill(wire.begin(), wire.end(), 0);
        std::shared_ptr<PdfReaderServerPacket> fast;
        const uint64_t deadline = PdfReaderServerState::now() + 2000;
        while (!(fast = dispatcher.state()->take()) && PdfReaderServerState::now() < deadline)
        {
            CSystem::sleepPrecise(2);
        }
        require(fast && fast->m_frame.m_requestId == 12 && fast->m_disposition == PdfReaderServerForward,
                "second worker completed before slow task was released");
        require(fast->m_bytes.size() == 19 && fast->m_bytes[18] == 3 && fast->m_deadline == fast->m_receivedAt + 1000,
                "borrowed input copied and original request deadline retained");
        dispatcher.state()->release(*fast);
        fast.reset();
        ++dispatcher.state()->m_epoch;
        gate->m_release.signal();
        std::shared_ptr<PdfReaderServerPacket> stale;
        const uint64_t staleDeadline = PdfReaderServerState::now() + 2000;
        while (!(stale = dispatcher.state()->take()) && PdfReaderServerState::now() < staleDeadline)
        {
            CSystem::sleepPrecise(2);
        }
        require(stale && stale->m_frame.m_requestId == 11 && stale->m_disposition == PdfReaderServerDrop,
                "old generation dropped before business");
        dispatcher.state()->release(*stale);
        stale.reset();
        dispatcher.finish();
    }
    catch (...)
    {
        gate->stopTask();
        dispatcher.finish();
        throw;
    }
    gate.reset();
    require(CTaskThreadManager::instance().count() == initial, "server worker IDs reclaimed");
}

void PdfReaderServerTests::integration(int32_t gatewayPid, const std::string& login, const std::string& password,
                                       bool registerOnly)
{
    require(gatewayPid > 0 && !login.empty() && !password.empty(), "isolated gateway and credentials required");
    PdfReaderServerTestClient client(gatewayPid);
    PdfReaderCoreAccountSnapshot value =
        client.wait([](const PdfReaderCoreAccountSnapshot& state) { return state.m_connected && !state.m_busy; });
    require(!value.m_authenticated && !value.m_vipLevel, "network ready is not legal account");
    value = client.operation(registerOnly ? PdfReaderAccountRegister : PdfReaderAccountLogin, login, password);
    require(value.m_authenticated && value.m_vipLevel == 0, "server verified project103 normal user");
    if (registerOnly)
    {
        client.close();
        std::puts("PDF_ACCOUNT_REGISTERED");
        return;
    }
    value = client.operation(PdfReaderAccountCreateQuestion);
    require(value.m_question[0] && value.m_orderId[0], "server question and order returned");
    std::istringstream question(value.m_question);
    int32_t left = 0, right = 0;
    char operation = 0;
    question >> left >> operation >> right;
    require(!question.fail() && (operation == '+' || operation == '-' || operation == '*'),
            "basic server question fixture");
    const std::string answer = std::to_string(operation == '+'   ? left + right
                                              : operation == '-' ? left - right
                                                                 : left * right);
    value = client.operation(PdfReaderAccountAnswer, std::string(), std::string(), answer);
    require(value.m_authenticated && value.m_vipLevel == 1 && value.m_orderState == 1 &&
                value.m_vipUntil == value.m_fulfilledUntil && value.m_vipUntil > value.m_serverUtc &&
                value.m_vipUntil - value.m_serverUtc <= 180 && value.m_vipUntil - value.m_serverUtc >= 170,
            "Account fulfilled 180-second project VIP");
    const uint64_t until = value.m_vipUntil;
    value = client.operation(PdfReaderAccountAnswer, std::string(), std::string(), answer);
    require(value.m_vipUntil == until, "same order does not grant twice");
    value = client.operation(PdfReaderAccountLogout);
    require(!value.m_authenticated && !value.m_vipLevel, "logout revokes online proof");
    client.close();
    std::puts("PDF_ACCOUNT_VIP180_OK");
}

void PdfReaderServerTests::latency(int32_t gatewayPid, const std::string& login, const std::string& password)
{
    require(gatewayPid > 0 && !login.empty() && !password.empty(), "fresh isolated latency account required");
    PdfReaderServerTestClient client(gatewayPid);
    client.wait([](const PdfReaderCoreAccountSnapshot& state) { return state.m_connected && !state.m_busy; });
    require(!client.snapshot().m_authenticated, "ready alone is not an authenticated account");
    require(client.operation(PdfReaderAccountRegister, login, password).m_authenticated != 0, "new registration");
    require(!client.operation(PdfReaderAccountLogout).m_authenticated, "registered account logout");
    require(client.operation(PdfReaderAccountLogin, login, password).m_authenticated != 0, "password login");
    client.operation(PdfReaderAccountRefresh);
    client.operation(PdfReaderAccountRefreshSession);
    PdfReaderCoreAccountSnapshot value = client.operation(PdfReaderAccountCreateQuestion);
    require(value.m_question[0] && value.m_orderId[0], "real server question and order");
    std::istringstream question(value.m_question);
    int32_t left = 0, right = 0;
    char operation = 0;
    question >> left >> operation >> right;
    require(!question.fail() && left >= -1000 && left <= 1000 && right >= -1000 && right <= 1000 &&
                (operation == '+' || operation == '-' || operation == '*'), "bounded server question fixture");
    client.operation(PdfReaderAccountQueryOrder);
    const int32_t answer = operation == '+' ? left + right : (operation == '-' ? left - right : left * right);
    value = client.operation(PdfReaderAccountAnswer, std::string(), std::string(), std::to_string(answer));
    require(value.m_authenticated && value.m_vipLevel == 1 && value.m_orderState == ACCOUNT_ORDER_FULFILLED,
            "real project103 demo VIP, no local grant");
    require(!client.operation(PdfReaderAccountLogout).m_authenticated, "final logout");
    client.close();
    const uint32_t operations[] = {ACCOUNT_REGISTER_PASSWORD, ACCOUNT_LOGIN_PASSWORD, ACCOUNT_QUERY_CHANNELS,
        ACCOUNT_QUERY_STATE, ACCOUNT_REFRESH_SESSION, ACCOUNT_CREATE_MATH_ORDER, ACCOUNT_ANSWER_QUESTION,
        ACCOUNT_QUERY_ORDER, ACCOUNT_LOGOUT};
    for (uint32_t id : operations)
    {
        require(client.metrics().succeeded(id), "each implemented interface has a real successful latency sample");
    }
}

void PdfReaderServerTests::sessionBoundary(int32_t gatewayPid, const std::string& login,
                                           const std::string& password)
{
    require(gatewayPid > 0 && !login.empty() && !password.empty(), "isolated existing account required");
    PdfReaderServerTestClient first(gatewayPid);
    first.wait([](const PdfReaderCoreAccountSnapshot& state) { return state.m_connected && !state.m_busy; });
    bool refused = false;
    try
    {
        first.operation(PdfReaderAccountLogin, login, password + "x");
    }
    catch (const std::exception&)
    {
        refused = true;
    }
    require(refused && !first.snapshot().m_authenticated && !first.snapshot().m_vipLevel,
            "wrong password cannot grant online identity or VIP");
    require(first.operation(PdfReaderAccountLogin, login, password).m_authenticated != 0,
            "correct login after rejected password");
    PdfReaderServerTestClient second(gatewayPid);
    second.wait([](const PdfReaderCoreAccountSnapshot& state) { return state.m_connected && !state.m_busy; });
    require(second.operation(PdfReaderAccountLogin, login, password).m_authenticated != 0,
            "independent sender replaces the old product session");
    require(first.metrics().observerThread() != std::thread::id() &&
            first.metrics().observerThread() == second.metrics().observerThread(),
            "both live accounts deliver their request results on one network executor");
    first.wait([](const PdfReaderCoreAccountSnapshot& state) { return !state.m_authenticated && !state.m_vipLevel; });
    require(first.operation(PdfReaderAccountLogin, login, password).m_authenticated != 0,
            "revoked sender can perform a new independent authentication");
    second.wait([](const PdfReaderCoreAccountSnapshot& state) { return !state.m_authenticated && !state.m_vipLevel; });
    second.close();
    require(first.operation(PdfReaderAccountRefresh).m_authenticated != 0,
            "closing replaced sender preserves the survivor and its identity");
    first.operation(PdfReaderAccountLogout);
    first.close();
}

void PdfReaderServerTests::recovery(int32_t gatewayPid, const std::string& login, const std::string& password)
{
    require(gatewayPid > 0 && !login.empty() && !password.empty(), "isolated recovery account required");
    PdfReaderServerTestClient client(gatewayPid);
    client.wait([](const PdfReaderCoreAccountSnapshot& state) { return state.m_connected && !state.m_busy; });
    require(client.operation(PdfReaderAccountLogin, login, password).m_authenticated != 0,
            "online identity before controlled service restart");
    const auto order = client.operation(PdfReaderAccountCreateQuestion);
    require(order.m_orderId[0] != 0, "existing pending order before restart");
    std::puts("PDF_ACCOUNT_WAIT_SERVICE_RESTART");
    std::fflush(stdout);
    client.wait([](const PdfReaderCoreAccountSnapshot& state)
                { return !state.m_connected && !state.m_authenticated && !state.m_vipLevel; });
    std::puts("PDF_ACCOUNT_RECONNECTING");
    std::fflush(stdout);
    client.wait([](const PdfReaderCoreAccountSnapshot& state)
                { return state.m_connected && state.m_authenticated && !state.m_busy; }, 20000);
    const auto restored = client.operation(PdfReaderAccountQueryOrder);
    require(std::string(restored.m_orderId) == order.m_orderId && restored.m_authenticated,
            "new generation verifies authority and queries the original order");
    client.operation(PdfReaderAccountLogout);
    client.close();
}

void PdfReaderServerTests::serviceBoundary()
{
    PdfReaderServerConfig config;
    std::shared_ptr<PdfReaderServerState> state(new PdfReaderServerState(config));
    const auto check = [&state](uint32_t operation, uint32_t product, uint64_t parent, uint32_t size,
                                bool expired, bool malformed, PdfReaderServerDisposition expected)
    {
        std::shared_ptr<PdfReaderServerPacket> packet(new PdfReaderServerPacket);
        packet->m_frame.m_kind = NI_REQUEST;
        packet->m_frame.m_productId = product;
        packet->m_frame.m_messageType = operation;
        packet->m_frame.m_requestId = 42;
        packet->m_origin.m_endpoint = 1;
        packet->m_epoch = state->m_epoch.load();
        packet->m_receivedAt = PdfReaderServerState::now() - (expired ? 1000 : 0);
        std::vector<uint8_t> body(size, 1);
        packet->m_bytes.resize(size + 16);
        uint32_t required = 0;
        require(NetInterfaceRpc::encode(NI_REQUEST, 100, parent, size ? body.data() : nullptr, size,
                    packet->m_bytes.data(), static_cast<uint32_t>(packet->m_bytes.size()), required) == NI_OK,
                "service boundary RPC fixture");
        if (malformed)
        {
            packet->m_bytes[0] = 0;
        }
        require(state->reserve(*packet), "finite direct worker fixture reserved");
        PdfReaderServerWorkTask task(state, packet);
        task.doTask();
        auto completed = state->take();
        require(completed == packet && packet->m_disposition == expected, "service allow/drop/reject boundary");
        if (!malformed)
        {
            require(packet->m_deadline == packet->m_receivedAt + 100, "reject and queued requests retain original deadline");
        }
        state->release(*packet);
    };
    for (uint32_t operation = ACCOUNT_REGISTER_PASSWORD; operation <= ACCOUNT_RESET_PASSWORD; ++operation)
    {
        check(operation, PROJECT_PDF_READER, 0, 0, false, false,
              operation == ACCOUNT_EVENT_SESSION_REPLACED ? PdfReaderServerReject : PdfReaderServerForward);
    }
    check(39999, PROJECT_PDF_READER, 0, 0, false, false, PdfReaderServerReject);
    check(40020, PROJECT_PDF_READER, 0, 0, false, false, PdfReaderServerReject);
    check(ACCOUNT_QUERY_STATE, 101, 0, 0, false, false, PdfReaderServerReject);
    check(ACCOUNT_QUERY_STATE, PROJECT_PDF_READER, 1, 0, false, false, PdfReaderServerReject);
    check(ACCOUNT_QUERY_STATE, PROJECT_PDF_READER, 0, 8193, false, false, PdfReaderServerReject);
    check(ACCOUNT_QUERY_STATE, PROJECT_PDF_READER, 0, 0, true, false, PdfReaderServerDrop);
    check(ACCOUNT_QUERY_STATE, PROJECT_PDF_READER, 0, 0, false, true, PdfReaderServerDrop);
}

void PdfReaderServerTests::disconnect(int32_t gatewayPid, const std::string& login, const std::string& password)
{
    require(gatewayPid > 0 && !login.empty() && !password.empty(), "isolated disconnect inputs");
    PdfReaderServerTestClient client(gatewayPid);
    client.wait([](const PdfReaderCoreAccountSnapshot& state) { return state.m_connected && !state.m_busy; });
    require(client.operation(PdfReaderAccountLogin, login, password).m_authenticated != 0,
            "authenticated before disconnect");
    std::puts("PDF_ACCOUNT_WAIT_DISCONNECT");
    std::fflush(stdout);
    const PdfReaderCoreAccountSnapshot value = client.wait([](const PdfReaderCoreAccountSnapshot& state)
                                                           { return !state.m_connected && !state.m_authenticated; });
    require(!value.m_vipLevel, "disconnected proof has no VIP");
    client.close();
}

void PdfReaderServerTests::vipBoundary(uint32_t id, int32_t gatewayPid, const std::string& login,
                                       const std::string& password)
{
    require(gatewayPid > 0 && !login.empty() && !password.empty(), "isolated VIP boundary inputs");
    PdfReaderServerTestClient client(gatewayPid);
    // 服务重新注册后，首次渠道查询可能尚未路由到账号节点；以成功的只读响应作为就绪依据。
    client.wait([](const PdfReaderCoreAccountSnapshot& state) {
        return state.m_connected && !state.m_busy && state.m_operation == ACCOUNT_QUERY_CHANNELS &&
            state.m_result == ACCOUNT_OK;
    }, 25000);
    PdfReaderCoreAccountSnapshot value = client.operation(PdfReaderAccountLogin, login, password);
    require(value.m_authenticated != 0, "VIP fixture authenticated");
    if (id == 7)
    {
        require(!value.m_mathEnabled && !value.m_vipLevel, "disabled channel is supplied by AccountServer");
        bool refused = false;
        try
        {
            client.operation(PdfReaderAccountCreateQuestion);
        }
        catch (const std::exception&)
        {
            refused = true;
        }
        value = client.snapshot();
        require(refused && !value.m_orderId[0] && !value.m_vipLevel,
                "closed channel cannot create an order or grant VIP");
        client.close();
        return;
    }
    if (id == 8)
    {
        require(value.m_vipLevel == 1 && value.m_vipUntil > value.m_serverUtc &&
                    value.m_vipUntil - value.m_serverUtc <= 15,
                "near-expiry server fixture");
        const uint64_t until = value.m_vipUntil;
        value = client.wait([until](const PdfReaderCoreAccountSnapshot& state)
                            { return state.m_serverUtc >= until && state.m_vipLevel == 0; }, 16000);
        require(value.m_authenticated && value.m_connected && !value.m_vipLevel,
                "VIP expires while legal account stays online");
        client.close();
        return;
    }
    require(value.m_vipLevel == 3, "high VIP fixture grade");
    const uint64_t before = value.m_vipUntil;
    value = client.operation(PdfReaderAccountCreateQuestion);
    std::istringstream question(value.m_question);
    int32_t left = 0, right = 0;
    char operation = 0;
    question >> left >> operation >> right;
    require(!question.fail() && (operation == '+' || operation == '-' || operation == '*'), "server high VIP question");
    const std::string answer = std::to_string(operation == '+'   ? left + right
                                              : operation == '-' ? left - right
                                                                 : left * right);
    value = client.operation(PdfReaderAccountAnswer, std::string(), std::string(), answer);
    require(value.m_authenticated && value.m_vipLevel == 3 && value.m_orderState == 1 &&
                value.m_vipUntil == before + 180 && value.m_fulfilledUntil == value.m_vipUntil,
            "server retains grade and appends 180 seconds");
    value = client.operation(PdfReaderAccountAnswer, std::string(), std::string(), answer);
    require(value.m_vipLevel == 3 && value.m_vipUntil == before + 180, "high VIP same order fulfilled exactly once");
    client.close();
}

void PdfReaderServerTests::run(uint32_t id, int32_t pid, const std::string& login, const std::string& password,
                               bool registerOnly)
{
    if (id == 23) { PdfReaderGatewayTests::concurrentLifecycle(); }
    else if (id == 22)
    {
        cancelBudget();
    }
    else if (id == 20 || id == 21)
    {
        accountBoundary(id, pid, login, password);
    }
    else if (id == 18)
    {
        channelRecovery(pid, login, password);
    }
    else if (id == 19)
    {
        PdfReaderServerSignal signals;
        require(signals.installed() && !signals.requested(), "stop handlers installed without stale intent");
        require(std::raise(SIGTERM) == 0 && signals.requested(), "signal requests owner cleanup without abort");
    }
    else if (id == 1)
    {
        parameters();
    }
    else if (id == 2)
    {
        dispatch();
    }
    else if (id == 3)
    {
        integration(pid, login, password, registerOnly);
    }
    else if (id == 4)
    {
        disconnect(pid, login, password);
    }
    else if (id == 5)
    {
        PdfReaderServerTestClient client(INT32_MAX);
        require(!client.snapshot().m_authenticated, "initial failed-gateway account is invalid");
        CSystem::sleepPrecise(20);
        require(!client.snapshot().m_authenticated && !client.snapshot().m_vipLevel,
                "missing gateway cannot grant VIP");
        const auto stopping = std::chrono::steady_clock::now();
        client.close();
        require(std::chrono::steady_clock::now() - stopping < std::chrono::seconds(5), "missing gateway closes within budget");
    }
    else if (id >= 6 && id <= 8)
    {
        vipBoundary(id, pid, login, password);
    }
    else if (id == 9)
    {
        PdfReaderGatewayTests::queueBoundary();
    }
    else if (id == 10)
    {
        PdfReaderGatewayTests::producers();
    }
    else if (id == 11)
    {
        PdfReaderGatewayTests::configuration();
    }
    else if (id == 12)
    {
        PdfReaderGatewayTests::transport(pid);
    }
    else if (id == 13)
    {
        PdfReaderAccountSenderTest::run();
    }
    else if (id == 14)
    {
        latency(pid, login, password);
    }
    else if (id == 15)
    {
        serviceBoundary();
    }
    else if (id == 16)
    {
        sessionBoundary(pid, login, password);
    }
    else if (id == 17)
    {
        recovery(pid, login, password);
    }
    else
    {
        throw std::runtime_error("invalid test id");
    }
}

void PdfReaderServerTests::channelRecovery(int32_t gatewayPid, const std::string& login, const std::string& password)
{
    require(gatewayPid > 0 && !login.empty() && !password.empty(), "owned recovery fixture required");
    PdfReaderServerTestClient client(gatewayPid, 500);
    client.wait([](const PdfReaderCoreAccountSnapshot& state) { return state.m_connected && !state.m_busy; });
    require(client.operation(PdfReaderAccountLogin, login, password).m_authenticated != 0, "initial login");
    require(client.snapshot().m_mathEnabled != 0, "initial authority channels");
    std::puts("PDF_ACCOUNT_WAIT_AUTHORITY_RESTART");
    std::fflush(stdout);
    client.wait([](const PdfReaderCoreAccountSnapshot& state) { return !state.m_connected && !state.m_authenticated; });
    std::puts("PDF_ACCOUNT_WAIT_CHANNEL_FAILURE");
    std::fflush(stdout);
    client.wait([](const PdfReaderCoreAccountSnapshot& state) {
        return state.m_connected && !state.m_busy && !state.m_mathEnabled &&
            !state.m_authenticated && state.m_operation == ACCOUNT_QUERY_CHANNELS && state.m_result != ACCOUNT_OK;
    });
    std::puts("PDF_ACCOUNT_CHANNEL_QUERY_FAILED");
    std::fflush(stdout);
    client.wait([](const PdfReaderCoreAccountSnapshot& state) {
        return state.m_connected && state.m_authenticated && state.m_mathEnabled && !state.m_busy;
    }, 20000);
    require(client.operation(PdfReaderAccountCreateQuestion).m_orderId[0] != 0,
        "resumed authority allows new question without a new login");
    client.operation(PdfReaderAccountLogout);
    client.close();
}

void PdfReaderServerTests::accountBoundary(uint32_t id, int32_t gatewayPid,
    const std::string& login, const std::string& password)
{
    require(gatewayPid > 0 && !login.empty() && !password.empty(), "owned boundary account required");
    PdfReaderServerTestClient client(gatewayPid);
    client.wait([](const PdfReaderCoreAccountSnapshot& state) { return state.m_connected && !state.m_busy; });
    require(client.operation(PdfReaderAccountLogin, login, password).m_authenticated != 0, "boundary account login");
    if (id == 20)
    {
        require(client.snapshot().m_vipLevel == 0, "fresh ordinary account fixture");
        client.operation(PdfReaderAccountCreateQuestion);
        for (int attempt = 1; attempt <= 5; ++attempt)
        {
            bool refused = false;
            try { client.operation(PdfReaderAccountAnswer, "", "", "2147483647"); }
            catch (const std::exception&) { refused = true; }
            const auto state = client.snapshot();
            require(refused && state.m_result == (attempt == 5 ? ACCOUNT_ATTEMPTS_EXHAUSTED : ACCOUNT_WRONG_ANSWER),
                "each wrong answer produces its actual authority result");
        }
        const auto exhausted = client.snapshot();
        require(exhausted.m_orderState == ACCOUNT_ORDER_EXHAUSTED && exhausted.m_attemptsLeft == 0 &&
            exhausted.m_authenticated && !exhausted.m_vipLevel, "exhausted response disables local answering without granting VIP");
        require(client.operation(PdfReaderAccountQueryOrder).m_orderState == ACCOUNT_ORDER_EXHAUSTED,
            "online order query confirms the exhausted authority state");
    }
    else
    {
        const auto begin = std::chrono::steady_clock::now();
        for (uint32_t round = 0; round < 120; ++round)
        {
            require(client.operation(PdfReaderAccountRefresh).m_authenticated != 0, "load query stays authenticated");
            require(client.operation(PdfReaderAccountRefreshSession).m_authenticated != 0, "load refresh keeps the current product session");
            CSystem::sleepPrecise(250);
        }
        require(std::chrono::steady_clock::now() - begin < std::chrono::seconds(100), "bounded query/refresh load duration");
    }
    client.operation(PdfReaderAccountLogout);
    client.close();
}

void PdfReaderServerTests::cancelBudget()
{
    PdfReaderServerConfig config;
    config.m_maxPending = config.m_maxCancelled = 2;
    PdfReaderServerState state(config);
    for (uint64_t id = 1; id <= 2000; ++id)
    {
        PdfReaderServerPacket root, cancel;
        root.m_epoch = state.m_epoch.load();
        root.m_frame.m_kind = NI_REQUEST;
        root.m_frame.m_requestId = id;
        cancel.m_frame.m_kind = NI_CANCEL;
        cancel.m_frame.m_requestId = id;
        require(state.reserve(root) && state.hasPendingRoot(id) && state.reserve(cancel), "root and cancel admitted within shared bound");
        state.release(cancel);
        require(state.hasPendingRoot(id), "cancel release preserves its still-queued root");
        state.release(root);
        require(!state.hasPendingRoot(id), "completed root releases all cancellation tracking");
    }
    PdfReaderServerPacket first, second, ready, closed, excess;
    first.m_frame.m_kind = second.m_frame.m_kind = NI_REQUEST;
    first.m_frame.m_requestId = 3001;
    second.m_frame.m_requestId = 3002;
    ready.m_disposition = PdfReaderServerReady;
    closed.m_disposition = PdfReaderServerClosed;
    require(state.reserve(first) && state.reserve(second), "ordinary budget filled");
    require(state.reserve(ready) && state.reserve(closed) && !state.reserve(excess),
        "full ordinary capacity preserves two bounded lifecycle slots");
    state.release(first); state.release(second); state.release(ready); state.release(closed);
    require(state.reserve(excess), "lifecycle and ordinary budgets fully returned");
    state.release(excess);
}