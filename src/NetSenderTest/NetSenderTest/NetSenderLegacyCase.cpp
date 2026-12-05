#include "NetSenderLegacyCase.h"
#include "NetSenderTestReport.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetSender/NetSenderLegacyState.h"
#include "PlatformTest/PlatformTestAPI.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#define LEGACY_CHECK SENDER_TEST_CHECK

template struct SenderLegacyFixtureAccess<&NetSenderLegacy::m_legacy>;

SenderLegacyRegistrationReceipt::SenderLegacyRegistrationReceipt() : m_count(0), m_valid(true), m_atMarker(0), m_finished(false)
{
}

void SenderLegacyRegistrationReceipt::receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type)
{
    if (type == HEART)
    {
        m_valid = m_valid && sendPid == static_cast<int32_t>(CSystem::currentProcessPid()) && length == 0;
        m_atMarker.store(m_count);
        m_finished.store(true);
        return;
    }
    const unsigned index = m_count++;
    if (index >= m_expected.size() || sendPid != static_cast<int32_t>(CSystem::currentProcessPid()) ||
        type != m_expected[index].first || !buffer || length != static_cast<int32_t>(m_expected[index].second.size()) ||
        std::memcmp(m_expected[index].second.data(), buffer, m_expected[index].second.size()) != 0)
    {
        m_valid = false;
        std::fprintf(stderr, "legacy wire mismatch at %u type=%d bytes=%d\n", index, static_cast<int>(type), length);
    }
}

void SenderLegacyRegistrationReceipt::waitMarker(unsigned expected)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!m_finished.load() && std::chrono::steady_clock::now() < deadline) { CSystem::Sleep(1); }
    const bool finished = m_finished.load();
    LEGACY_CHECK(finished && std::chrono::steady_clock::now() < deadline);
    const unsigned received = m_atMarker.load();
    if (received != expected)
    {
        throw SenderTestFailure(__FILE__, __LINE__, CStringManager::Format(
            "legacy marker received after %u packets, expected %u", received, expected));
    }
    m_finished.store(false);
}

void SenderLegacyRegistrationReceipt::checkRoute(const NetSenderLegacyState& state, bool clientManager,
    const std::string& info, const std::string& registrationBytes)
{
    NetSenderLegacy& api = NetSenderLegacy::instance();
    ProcessWork& receiver = NetSender::backend().processWork();
    const std::string& target = clientManager ? state.m_netClientManagerName : state.m_netServerManagerName;
    SenderLegacyRegistrationReceipt wire;
    SenderLegacyObserver listener;
    const MessageType type = clientManager ? MESSAGE : SERVER_MESSAGE;
    const int32_t pid = static_cast<int32_t>(CSystem::currentProcessPid());
    const int32_t base = clientManager ? 0x10203040 : 0x50607010;
    const std::string registration("S\0i", 3);
    if (!clientManager) { wire.m_expected.emplace_back(SERVER_INIT, registration); }
    std::string body[4];
    for (unsigned i = 0; i < 4; ++i)
    {
        const char data[3] = {static_cast<char>((clientManager ? 'A' : 'a') + i), '\0', static_cast<char>('1' + i)};
        body[i].assign(data, sizeof(data));
        const int32_t id = base + i;
        const int32_t client = clientManager ? pid : 700 + i;
        std::string packet(reinterpret_cast<const char*>(&id), sizeof(id));
        packet.append(reinterpret_cast<const char*>(&client), sizeof(client));
        wire.m_expected.emplace_back(type, packet + body[i]);
    }
    wire.m_expected.emplace_back(clientManager ? CLIENT_INIT : CLIENT_INIT_RESPONSE, registrationBytes);
    // 本阶段只有目标逻辑名已发布。拆掉接收器和名称缓存后再切换到另一侧。
    const auto stop = [](ProcessWork* process) { process->uninitReceive(); };
    std::unique_ptr<ProcessWork, decltype(stop)> guard(&receiver, stop);
    LEGACY_CHECK(receiver.setReceiveName(target) && receiver.addProcessReceiveCallback(&wire));
    if (clientManager) { api.initServerReceive(&listener); }
    else { api.initClientReceive(&listener); }
    LEGACY_CHECK(receiver.initReceive(256, 8, 0, 0, 0, 0));
    if (!clientManager) { api.initServer(registration); }
    for (unsigned i = 0; i < 4; ++i)
    {
        const int32_t id = base + i, client = 700 + i, length = static_cast<int32_t>(body[i].size());
        // 前两个同步重载都须在 Post 工作线程启动前完成共享提交。
        if (i == 2) { LEGACY_CHECK(receiver.initPostThread()); }
        if (clientManager)
        {
            switch (i)
            {
            case 0: api.sendServer(id, body[i]); break;
            case 1: api.sendServer(id, body[i].data(), length); break;
            case 2: api.postServer(id, body[i]); break;
            case 3: api.postServer(id, body[i].data(), length); break;
            }
        }
        else
        {
            switch (i)
            {
            case 0: api.sendClient(id, client, body[i]); break;
            case 1: api.sendClient(id, client, body[i].data(), length); break;
            case 2: api.postClient(id, client, body[i]); break;
            case 3: api.postClient(id, client, body[i].data(), length); break;
            }
        }
        // 标记和本条报文走同一发送路径。单一接收线程交付标记时已完成前一条的所有回调。
        const bool marked = i < 2 ? receiver.send(target, nullptr, 0, HEART) : receiver.post(target, nullptr, 0, HEART);
        LEGACY_CHECK(marked);
        wire.waitMarker(i + (clientManager ? 1U : 2U));
        LEGACY_CHECK(listener.take(type, id, clientManager ? pid : 0, body[i]));
    }
    // 转发回调已逐条核对完毕，再分别核对注册请求和应答是否到达各自的专属名称。
    if (clientManager) { api.initClient(7, "service", info); }
    else { api.sendClientInitResponse(9, pid, info); }
    LEGACY_CHECK(receiver.send(target, nullptr, 0, HEART));
    wire.waitMarker(static_cast<unsigned>(wire.m_expected.size()));
    guard.reset();
    LEGACY_CHECK(wire.m_valid && wire.m_count == wire.m_expected.size());
}

int SenderLegacyRegistrationChild()
{
    SenderLegacyRegistrationReceipt receipt;
    NetSenderLegacy& api = NetSenderLegacy::instance();
    NetSenderLegacyState*& slot = api.*senderLegacyMember(receipt);
    NetSenderLegacyState isolated(*slot);
    const int32_t pid = static_cast<int32_t>(CSystem::currentProcessPid());
    const std::string name = "NetSenderLegacyTest." + std::to_string(pid);
    isolated.m_netClientManagerName = name;
    isolated.m_netServerManagerName = name;
    const auto restore = [&slot](NetSenderLegacyState* original) { slot = original; };
    std::unique_ptr<NetSenderLegacyState, decltype(restore)> original(slot, restore);
    slot = &isolated;

    const std::string info("x\0y", 3);
    ProtoMessage request, response;
    request[SERVER_ID] = 7;
    request[SERVER_NAME] = std::string("service");
    request[CLIENT_PID] = pid;
    request[CLIENT_NAME] = CSystem::GetCurrentExeFullName();
    request[CLIENT_INIT_INFO] = info;
    response[CONNECT_ID] = 9;
    response[CLIENT_PID] = pid;
    response[CLIENT_INIT_RESPONSE_INFO] = info;
    std::string requestBytes, responseBytes;
    LEGACY_CHECK(request.toString(requestBytes) && response.toString(responseBytes));
    receipt.m_expected.emplace_back(CLIENT_INIT, requestBytes);
    receipt.m_expected.emplace_back(CLIENT_INIT_RESPONSE, responseBytes);
    ProcessWork& receiver = NetSender::backend().processWork();
    LEGACY_CHECK(receiver.setReceiveName(name) && receiver.addProcessReceiveCallback(&receipt));
    const auto stop = [](ProcessWork* process) { process->uninitReceive(); };
    std::unique_ptr<ProcessWork, decltype(stop)> guard(&receiver, stop);
    // 接收块可容纳完整 1 MiB，确保测到的是发送端拒绝，而非运输块太小。
    LEGACY_CHECK(receiver.initReceive(1048576 + 12, 2, 0, 0, 0, 0));
    api.initClient(7, "service", info);
    api.sendClientInitResponse(9, pid, info);
    std::string limit(1048512, 'z');
    api.initClient(7, std::string(128, 'n'), limit);
    api.sendClientInitResponse(9, pid, limit);
    // 名称和初始化内容之和恰好允许；加入程序名后才会越过 ProtoMessage 的 1 MiB 上限。
    isolated.m_currentExeFullName.assign(128, 'e');
    limit.resize(limit.size() - 7);
    api.initClient(7, "service", limit);
    // 同一线程连续同步发送到同一代收件箱，标记抵达后此前所有通知均已交付。
    LEGACY_CHECK(receiver.send(name, nullptr, 0, HEART));
    receipt.waitMarker(2);
    guard.reset();
    if (!receipt.m_valid || receipt.m_count != 2)
    {
        throw SenderTestFailure(__FILE__, __LINE__, CStringManager::Format(
            "legacy registration received %u notifications, expected two valid records", receipt.m_count));
    }
    isolated.m_netClientManagerName = name + ".client";
    isolated.m_netServerManagerName = name + ".server";
    isolated.m_currentExeFullName = original->m_currentExeFullName;
    SenderLegacyRegistrationReceipt::checkRoute(isolated, true, info, requestBytes);
    SenderLegacyRegistrationReceipt::checkRoute(isolated, false, info, responseBytes);
    return 0;
}

SenderLegacyObserver::SenderLegacyObserver() : m_calls(0), m_type(INIT), m_first(0), m_second(0), m_size(0)
{
}

void SenderLegacyObserver::record(MessageType type, int32_t first, int32_t second, const char* bytes, int32_t size)
{
    ++m_calls;
    m_type = type;
    m_first = first;
    m_second = second;
    m_size = size;
    m_body.clear();
    if (bytes && size > 0 && size <= 1048576) { m_body.assign(bytes, static_cast<size_t>(size)); }
}

bool SenderLegacyObserver::take(MessageType type, int32_t first, int32_t second, const std::string& body)
{
    const bool correct = m_calls == 1 && m_type == type && m_first == first && m_second == second &&
        m_size == static_cast<int32_t>(body.size()) && m_body == body;
    m_calls = 0;
    return correct;
}

void SenderLegacyObserver::clientInitResponse(int32_t server, const char* bytes, int32_t size)
{
    record(CLIENT_INIT_RESPONSE, server, 0, bytes, size);
}
void SenderLegacyObserver::ServerMessage(int32_t server, const char* bytes, int32_t size)
{
    record(SERVER_MESSAGE, server, 0, bytes, size);
}
void SenderLegacyObserver::clientInit(int32_t connection, int32_t client, const char* bytes, int32_t size)
{
    record(CLIENT_INIT, connection, client, bytes, size);
}
void SenderLegacyObserver::serverInitResponse(const char* bytes, int32_t size)
{
    record(SERVER_INIT_RESPONSE, 0, 0, bytes, size);
}
void SenderLegacyObserver::ClientMessage(int32_t connection, int32_t client, const char* bytes, int32_t size)
{
    record(MESSAGE, connection, client, bytes, size);
}
void SenderLegacyObserver::NetClientMessage(const char* bytes, int32_t size)
{
    record(NET_CLIENT_MESSAGE, 0, 0, bytes, size);
}
void SenderLegacyObserver::NetClientMessage(int32_t connection, const char* bytes, int32_t size)
{
    record(NET_CLIENT_MESSAGE, connection, 0, bytes, size);
}
void SenderLegacyObserver::NetServerMessage(const char* bytes, int32_t size)
{
    record(NET_SERVER_MESSAGE, 0, 0, bytes, size);
}

int SenderLegacyCompatibility()
{
    NetSenderLegacy& api = NetSenderLegacy::instance();
    const int32_t id = 0x1020304, pid = static_cast<int32_t>(CSystem::currentProcessPid());
    const std::string body("x\0y", 3);
    const std::string single = api.netServerMessage(id, body);
    const std::string pair = api.netClientMessage(id, body);
    const std::string idBytes(reinterpret_cast<const char*>(&id), sizeof(id));
    const std::string pidBytes(reinterpret_cast<const char*>(&pid), sizeof(pid));
    LEGACY_CHECK(single == idBytes + body && pair == idBytes + pidBytes + body);
    LEGACY_CHECK(api.netServerMessage(id, body.data(), 3) == single && api.netClientMessage(id, body.data(), 3) == pair);
    LEGACY_CHECK(api.netServerMessage(id, nullptr, 0) == idBytes && api.netClientMessage(id, nullptr, 0) == idBytes + pidBytes);
    const std::string limit(1048512, 'a');
    LEGACY_CHECK(api.netServerMessage(id, limit) == idBytes + limit && api.netClientMessage(id, limit) == idBytes + pidBytes + limit);
    const std::string oversized = limit + "z";
    LEGACY_CHECK(api.netServerMessage(id, oversized).empty() && api.netClientMessage(id, oversized).empty());
    LEGACY_CHECK(api.netServerMessage(id, oversized.data(), 1048513).empty() && api.netClientMessage(id, oversized.data(), 1048513).empty());
    LEGACY_CHECK(api.netServerMessage(id, nullptr, 1).empty() && api.netClientMessage(id, nullptr, 1).empty());
    LEGACY_CHECK(api.netServerMessage(id, body.data(), -1).empty() && api.netClientMessage(id, body.data(), -1).empty());

    SenderLegacyObserver callbacks;
    ProcessReceiveCallback& client = static_cast<ClientReceiveCallback&>(callbacks);
    ProcessReceiveCallback& server = static_cast<ServerReceiveCallback&>(callbacks);
    // 两种四字节和八字节首部各自从公开封包方法获得，数据按原生 int32_t 解释。
    client.receive(73, pair.data(), static_cast<int32_t>(pair.size()), SERVER_MESSAGE);
    LEGACY_CHECK(callbacks.take(SERVER_MESSAGE, id, 0, body));
    client.receive(73, single.data(), static_cast<int32_t>(single.size()), NET_SERVER_MESSAGE);
    LEGACY_CHECK(callbacks.take(NET_SERVER_MESSAGE, 0, 0, body));
    client.receive(73, body.data(), 3, NET_CLIENT_MESSAGE);
    LEGACY_CHECK(callbacks.take(NET_CLIENT_MESSAGE, 0, 0, body));
    server.receive(73, pair.data(), static_cast<int32_t>(pair.size()), MESSAGE);
    LEGACY_CHECK(callbacks.take(MESSAGE, id, pid, body));
    server.receive(73, single.data(), static_cast<int32_t>(single.size()), NET_CLIENT_MESSAGE);
    LEGACY_CHECK(callbacks.take(NET_CLIENT_MESSAGE, id, 0, body));
    server.receive(73, body.data(), 3, NET_SERVER_MESSAGE);
    LEGACY_CHECK(callbacks.take(NET_SERVER_MESSAGE, 0, 0, body));
    server.receive(73, body.data(), 3, SERVER_INIT_RESPONSE);
    LEGACY_CHECK(callbacks.take(SERVER_INIT_RESPONSE, 0, 0, body));
    // ProcessWork 的空报文以空指针和零长度交付，三个无子头的业务分支都应通知一次。
    client.receive(73, nullptr, 0, NET_CLIENT_MESSAGE);
    LEGACY_CHECK(callbacks.take(NET_CLIENT_MESSAGE, 0, 0, std::string()));
    server.receive(73, nullptr, 0, SERVER_INIT_RESPONSE);
    LEGACY_CHECK(callbacks.take(SERVER_INIT_RESPONSE, 0, 0, std::string()));
    server.receive(73, nullptr, 0, NET_SERVER_MESSAGE);
    LEGACY_CHECK(callbacks.take(NET_SERVER_MESSAGE, 0, 0, std::string()));
    client.receive(73, pair.data(), 8, SERVER_MESSAGE);
    LEGACY_CHECK(callbacks.take(SERVER_MESSAGE, id, 0, std::string()));
    server.receive(73, single.data(), 4, NET_CLIENT_MESSAGE);
    LEGACY_CHECK(callbacks.take(NET_CLIENT_MESSAGE, id, 0, std::string()));

    ProtoMessage response, registration;
    response[SERVER_ID] = id;
    response[CLIENT_INIT_RESPONSE_INFO] = body;
    registration[CONNECT_ID] = id;
    registration[CLIENT_PID] = pid;
    registration[CLIENT_INIT_INFO] = body;
    const std::string responseBytes = response.toString(), registrationBytes = registration.toString();
    client.receive(73, responseBytes.data(), static_cast<int32_t>(responseBytes.size()), CLIENT_INIT_RESPONSE);
    LEGACY_CHECK(callbacks.take(CLIENT_INIT_RESPONSE, id, 0, body));
    server.receive(73, registrationBytes.data(), static_cast<int32_t>(registrationBytes.size()), CLIENT_INIT);
    LEGACY_CHECK(callbacks.take(CLIENT_INIT, id, pid, body));

    // 对于有首部的四条路由，长度比其最小首部少一个字节时不得发出业务通知。
    client.receive(73, pair.data(), 7, SERVER_MESSAGE);
    client.receive(73, single.data(), 3, NET_SERVER_MESSAGE);
    server.receive(73, pair.data(), 7, MESSAGE);
    server.receive(73, single.data(), 3, NET_CLIENT_MESSAGE);
    client.receive(73, nullptr, 0, SERVER_MESSAGE);
    client.receive(73, nullptr, 0, NET_SERVER_MESSAGE);
    client.receive(73, nullptr, 0, CLIENT_INIT_RESPONSE);
    server.receive(73, nullptr, 0, MESSAGE);
    server.receive(73, nullptr, 0, NET_CLIENT_MESSAGE);
    server.receive(73, nullptr, 0, CLIENT_INIT);
    client.receive(73, responseBytes.data(), 0, CLIENT_INIT_RESPONSE);
    server.receive(73, registrationBytes.data(), 0, CLIENT_INIT);
    ProtoMessage invalid;
    invalid[SERVER_ID] = "wrong type";
    invalid[CLIENT_INIT_RESPONSE_INFO] = body;
    const std::string invalidBytes = invalid.toString();
    client.receive(73, invalidBytes.data(), static_cast<int32_t>(invalidBytes.size()), CLIENT_INIT_RESPONSE);
    server.receive(73, invalidBytes.data(), static_cast<int32_t>(invalidBytes.size()), CLIENT_INIT);
    client.receive(73, nullptr, 1, NET_CLIENT_MESSAGE);
    server.receive(73, nullptr, 1, NET_SERVER_MESSAGE);
    client.receive(73, body.data(), -1, NET_CLIENT_MESSAGE);
    server.receive(73, body.data(), -1, NET_SERVER_MESSAGE);
    const std::string tooLarge(1048577, 'a');
    client.receive(73, tooLarge.data(), static_cast<int32_t>(tooLarge.size()), NET_CLIENT_MESSAGE);
    server.receive(73, tooLarge.data(), static_cast<int32_t>(tooLarge.size()), NET_SERVER_MESSAGE);
    client.receive(73, body.data(), 3, HEART);
    server.receive(73, body.data(), 3, HEART);
    LEGACY_CHECK(callbacks.m_calls == 0);
    const std::vector<std::string> args = {CSystem::currentExecutablePathUtf8(), "--legacy-fixture"};
    std::string output;
    const int result = PlatformTest::runDesktopProcess(args, 15, output);
    if (result != 0)
    {
        throw SenderTestFailure(__FILE__, __LINE__, "--legacy-fixture returned " + std::to_string(result) + "\n" + output, result);
    }
    return result;
}