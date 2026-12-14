#include "NetSenderTest.h"
#include "NetSenderServiceConfigCases.h"
#include "NetSenderTestReport.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetSenderTlsCase.h"
#include "NetSenderPreparedLocalTest.h"
#include "NetSenderLegacyCase.h"
#include "NetSenderInboxInspection.h"
#include "../../NetGatewayTest/NetGatewayTest/NetInboxTestAccess.h"
#include "CSystem/CSystemAPI.h"
#include "PlatformTest/PlatformTestAPI.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <vector>

#define CHECK_TEST SENDER_TEST_CHECK

SenderTestClient::SenderTestClient() :
m_client(nullptr), m_requestTicket(0), m_dataTicket(0)
{
}

SenderTestClient::~SenderTestClient()
{
    NetSender& api = NetSender::instance();
    if (api.destroyClient(m_client) == NI_OK)
    {
        return;
    }
    // 失败断言和正常作用域退出共用此路径；监听器、增长回调与执行者须比本守卫活得久。
    api.closeGateway(m_client, NI_CANCELLED);
    for (;;)
    {
        api.pollGateway(m_client);
        if (m_requestTicket && api.sendResult(m_client, m_requestTicket) != NI_READY)
        {
            m_requestTicket = 0;
        }
        if (m_dataTicket && api.sendResult(m_client, m_dataTicket) != NI_READY)
        {
            m_dataTicket = 0;
        }
        if (api.destroyClient(m_client) == NI_OK)
        {
            return;
        }
        CSystem::Sleep(1);
    }
}

SenderTestRawListener::SenderTestRawListener() : m_events(0)
{
}

void SenderTestRawListener::onRawLocalReady(uint64_t, int32_t)
{
    ++m_events;
}

bool SenderTestRawListener::onRawLocalRecord(uint64_t, const NetInterfaceTunnelRecord&)
{
    ++m_events;
    return true;
}

void SenderTestRawListener::onRawLocalClosed(uint64_t, int32_t)
{
    ++m_events;
}

void SenderTestRawListener::onReady(uint64_t)
{
    ++m_events;
}

bool SenderTestRawListener::onFrame(uint64_t, const NetInterfaceFrame&)
{
    ++m_events;
    return true;
}

void SenderTestRawListener::onClosed(uint64_t, int32_t, int32_t)
{
    ++m_events;
}

void SenderTestRawListener::onLinkReady(uint64_t, const NetInterfaceLinkPeer&)
{
    ++m_events;
}

bool SenderTestRawListener::onLinkControl(uint64_t, const NetInterfaceFrame&)
{
    ++m_events;
    return true;
}

bool SenderTestRawListener::onLinkRecord(uint64_t, const NetInterfaceTunnelRecord&)
{
    ++m_events;
    return true;
}

void SenderTestRawListener::onLinkClosed(uint64_t, int32_t)
{
    ++m_events;
}

SenderTestReceipt::SenderTestReceipt() : m_status(0)
{
}

void SenderTestReceipt::receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type)
{
    const char expected[][3] = {{'N', 0, 'S'}, {'E', 'N', 'D'}};
    const int received = m_status.load();
    const bool match = received >= 0 && received < 2 && sendPid == static_cast<int32_t>(CSystem::currentProcessPid()) &&
        static_cast<int32_t>(type) == NET_SENDER_LOCAL_MESSAGE && buffer && length == sizeof(expected[0]) &&
        std::memcmp(buffer, expected[received], sizeof(expected[0])) == 0;
    m_status.store(match ? received + 1 : -1);
}

/** 对照独立的 56 字节 NIP2 头布局
@return 全部通过返回0
*/
static int Packets()
{
    const uint8_t data[] = {17,0,255};
    uint8_t bytes[59] = {}, expected[59] = {};
    std::memcpy(expected, "NIP2", 4);
    expected[7] = 2;
    expected[11] = 1;
    expected[15] = 2;
    expected[16] = 42;
    expected[47] = 73;
    expected[51] = 3;
    std::memcpy(expected + 56, data, 3);
    NetSenderLocalPacketView packet = {};
    packet.m_kind = NET_LOCAL_DATA;
    packet.m_packet = 0x100000002ULL;
    packet.m_source[0] = 42;
    packet.m_target[15] = 73;
    packet.m_data = data;
    packet.m_size = sizeof(data);
    uint32_t required = 0;
    CHECK_TEST(NetSenderLocalPacket::encode(packet, nullptr, 0, required) == NI_BUFFER_TOO_SMALL && required == sizeof(bytes));
    CHECK_TEST(NetSenderLocalPacket::encode(packet, bytes, sizeof(bytes), required) == NI_OK && !std::memcmp(bytes, expected, sizeof(bytes)));
    NetSenderLocalPacketView read = {};
    CHECK_TEST(NetSenderLocalPacket::parse(expected, sizeof(expected), read) == NI_OK && read.m_kind == NET_LOCAL_DATA &&
        read.m_packet == 0x100000002ULL && read.m_data == expected + 56 && read.m_size == 3 &&
        NetSenderLocalPacket::sameGeneration(read.m_source, packet.m_source) && NetSenderLocalPacket::sameGeneration(read.m_target, packet.m_target));
    packet.m_target[15] = 0;
    CHECK_TEST(NetSenderLocalPacket::encode(packet, bytes, sizeof(bytes), required) == NI_INVALID_ARGUMENT &&
        required == 0 && !std::memcmp(bytes, expected, sizeof(bytes)));
    CHECK_TEST(NetSenderLocalPacket::parse(expected, sizeof(expected) - 1, read) == NI_PROTOCOL_ERROR && !read.m_data && read.m_size == 0);
    return 0;
}

/** 依据累计收发语义检查重复及跳号
@return 全部通过返回0
*/
static int Window()
{
    NetSenderLocalWindow window;
    CHECK_TEST(window.next() == 1 && window.receipt() == 0 && window.outstanding() == 0);
    CHECK_TEST(window.published(2) == NI_INVALID_STATE && window.next() == 1 && window.published(1) == NI_OK);
    CHECK_TEST(window.published(2) == NI_OK && window.outstanding() == 2);
    CHECK_TEST(window.acknowledge(3) == NI_PROTOCOL_ERROR && window.outstanding() == 2);
    CHECK_TEST(window.acknowledge(1) == NI_OK && window.acknowledge(1) == NI_OK && window.outstanding() == 1);
    CHECK_TEST(window.acknowledge(2) == NI_OK && window.outstanding() == 0);
    CHECK_TEST(window.received(2) == NI_PROTOCOL_ERROR && window.receipt() == 0 && window.received(1) == NI_OK);
    CHECK_TEST(window.received(1) == NI_NOT_FOUND && window.received(2) == NI_OK && window.receipt() == 2);
    return 0;
}

/** 通过桌面提供方的公开门面确认独立上下文
@return 全部通过返回0
*/
static int Client()
{
    NetSender& api = NetSender::instance();
    NetSenderClient* client = nullptr;
    CHECK_TEST(NetSender::pointerBytes() == sizeof(void*) && NetSender::configureWorkers(1) == NI_OK && NetSender::configureWorkers(2) == NI_NOT_SUPPORTED);
    CHECK_TEST(api.createClient(client) == NI_OK && client);
    NetSenderClient* original = client;
    uint64_t generation = 1;
    bool ready = true;
    const bool valid = api.createClient(client) == NI_INVALID_ARGUMENT && client == original &&
        api.gatewayState(client, generation, ready) == NI_OK && !ready && generation == 0;
    CHECK_TEST(api.destroyClient(client) == NI_OK && !client && valid && api.destroyClient(client) == NI_OK);
    return 0;
}

/** 测量 NIP2 发送方复制 1024 字节密文到现成缓冲的成本
@return 成功返回0
*/
static int Benchmark()
{
    uint8_t data[1024] = {}, output[1080];
    NetSenderLocalPacketView packet = {};
    packet.m_kind = NET_LOCAL_DATA;
    packet.m_packet = 1;
    packet.m_source[0] = 1;
    packet.m_target[0] = 2;
    packet.m_data = data;
    packet.m_size = sizeof(data);
    for (uint32_t i = 0; i < sizeof(data); ++i)
    {
        data[i] = static_cast<uint8_t>(i);
    }
    auto volatile encode = &NetSenderLocalPacket::encode;
    LibraryBenchmark::run("sender.encode1024", [&](uint32_t count) -> uint64_t {
        uint64_t sum = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            uint32_t n = 0;
            if (encode(packet, output, sizeof(output), n) != NI_OK || n != sizeof(output))
            {
                throw std::runtime_error("NIP2 encode");
            }
            sum += n + output[(sizeof(output) - sizeof(data)) + (i & 1023)];
        }
        return sum;
    });
    return 0;
}

/** 连续发布确认
@return 全部通过为0
*/
static int RepeatedOperations()
{
    NetSenderLocalWindow window;
    for (uint64_t packet = 1; packet <= kSenderWindowRounds; ++packet)
    {
        if ((packet - 1) % 64 == 0 && NetSenderTestReport::stopRequested()) { return kSenderTestCancelled; }
        CHECK_TEST(window.next() == packet && window.published(packet) == NI_OK && window.outstanding() == 1);
        CHECK_TEST(window.received(packet) == NI_OK && window.receipt() == packet);
        CHECK_TEST(window.received(packet) == NI_NOT_FOUND && window.acknowledge(packet) == NI_OK);
        CHECK_TEST(window.acknowledge(packet) == NI_OK && window.outstanding() == 0);
    }
    return 0;
}

/** 用固定控制头和完整边界正文核对编码长度与输出所有权
@return 全部通过为0
*/
static int PacketLimits()
{
    const uint32_t kinds[] = {NET_LOCAL_OPEN, NET_LOCAL_ACK, NET_LOCAL_END};
    const uint8_t body = 0xbc;
    for (size_t i = 0; i < 3; ++i)
    {
        const bool open = i == 0;
        const uint32_t size = open ? 57 : 56;
        uint8_t wire[57] = {}, expected[57] = {};
        std::memcpy(expected, "NIP2", 4);
        expected[7] = open ? 1 : static_cast<uint8_t>(i + 2);
        expected[15] = i == 2 ? 0 : 1;
        expected[31] = 5;
        expected[32] = open ? 0 : 7;
        expected[51] = open ? 1 : 0;
        expected[56] = open ? body : 0;
        NetSenderLocalPacketView packet = {};
        packet.m_kind = kinds[i];
        packet.m_packet = i == 2 ? 0 : 1;
        packet.m_source[15] = 5;
        packet.m_target[0] = open ? 0 : 7;
        packet.m_data = open ? &body : nullptr;
        packet.m_size = open ? 1 : 0;
        uint32_t required = 0;
        CHECK_TEST(NetSenderLocalPacket::encode(packet, wire, size, required) == NI_OK && required == size);
        CHECK_TEST(std::memcmp(wire, expected, sizeof(wire)) == 0);
        NetSenderLocalPacketView read = {};
        CHECK_TEST(NetSenderLocalPacket::parse(expected, size, read) == NI_OK && read.m_kind == kinds[i] &&
            read.m_packet == packet.m_packet && read.m_data == (open ? expected + 56 : nullptr) && read.m_size == packet.m_size);
    }
    std::vector<uint8_t> data(16384), bytes(16442, 0x9b);
    for (size_t i = 0; i < data.size(); ++i) { data[i] = static_cast<uint8_t>(i); }
    NetSenderLocalPacketView packet = {};
    packet.m_kind = NET_LOCAL_DATA;
    packet.m_packet = 1;
    packet.m_source[1] = 3;
    packet.m_target[14] = 9;
    packet.m_data = data.data();
    packet.m_size = static_cast<uint32_t>(data.size());
    uint32_t required = 0;
    CHECK_TEST(NetSenderLocalPacket::encode(packet, bytes.data() + 1, 16439, required) == NI_BUFFER_TOO_SMALL &&
        required == 16440 && bytes == std::vector<uint8_t>(16442, 0x9b));
    CHECK_TEST(NetSenderLocalPacket::encode(packet, bytes.data() + 1, 16440, required) == NI_OK && required == 16440);
    CHECK_TEST(bytes.front() == 0x9b && bytes.back() == 0x9b && bytes[51] == 0x40 && bytes[52] == 0 &&
        std::memcmp(bytes.data() + 57, data.data(), data.size()) == 0);
    NetSenderLocalPacketView read = {};
    CHECK_TEST(NetSenderLocalPacket::parse(bytes.data() + 1, required, read) == NI_OK &&
        read.m_size == data.size() && read.m_data == bytes.data() + 57);

    // 使用完整、对齐的对象验证重叠及相邻的输出区间。
    NetSenderLocalPacketView end = {};
    end.m_kind = NET_LOCAL_END;
    end.m_source[0] = end.m_target[0] = 1;
    uint32_t storage[15] = {};
    uint8_t* wire = reinterpret_cast<uint8_t*>(storage);
    CHECK_TEST(NetSenderLocalPacket::encode(end, nullptr, 0, end.m_kind) == NI_INVALID_ARGUMENT &&
        end.m_kind == NET_LOCAL_END);
    CHECK_TEST(NetSenderLocalPacket::encode(end, wire, 56, storage[0]) == NI_INVALID_ARGUMENT &&
        storage[0] == 0);
    CHECK_TEST(NetSenderLocalPacket::encode(end, wire, 56, storage[14]) == NI_OK && storage[14] == 56 &&
        NetSenderLocalPacket::parse(wire, 56, read) == NI_OK && read.m_kind == NET_LOCAL_END);
    uint32_t word = 73;
    packet.m_data = reinterpret_cast<uint8_t*>(&word);
    packet.m_size = sizeof(word);
    CHECK_TEST(NetSenderLocalPacket::encode(packet, nullptr, 0, word) == NI_INVALID_ARGUMENT && word == 73);
    CHECK_TEST(NetSenderLocalPacket::encode(packet, reinterpret_cast<uint8_t*>(&word), 1, required) == NI_INVALID_ARGUMENT &&
        required == 0 && word == 73);
    CHECK_TEST(NetSenderLocalPacket::encode(end, reinterpret_cast<uint8_t*>(&end), 1, required) == NI_INVALID_ARGUMENT &&
        required == 0 && end.m_kind == NET_LOCAL_END);
    CHECK_TEST(NetSenderLocalPacket::parse(reinterpret_cast<const uint8_t*>(&end), 1, end) == NI_INVALID_ARGUMENT &&
        end.m_kind == NET_LOCAL_END);
    return 0;
}

/** 核对准备前的配置拒绝、每客户端诊断及静止状态
@return 全部通过为0
*/
static int Unprepared()
{
    NetSender& api = NetSender::instance();
    SenderTestClient first, second;
    CHECK_TEST(api.createClient(first.m_client) == NI_OK && api.createClient(second.m_client) == NI_OK &&
        first.m_client != second.m_client);
    uint64_t id = 91;
    CHECK_TEST(api.beginRequest(second.m_client, 0, 1, 0, id) == NI_INVALID_ARGUMENT && id == 0);
    NetConnectionPoolConfig connection;
    LockFreeHashMapPoolConfig requests;
    NetSenderSubmissionPools submission;
    NetSenderGatewayOptions options = {};
    CHECK_TEST(api.configureDispatch(first.m_client, false) == NI_INVALID_STATE);
    CHECK_TEST(api.configureConnectionPools(first.m_client, connection) == NI_INVALID_STATE);
    CHECK_TEST(api.configureRequestPool(first.m_client, requests) == NI_INVALID_STATE);
    CHECK_TEST(api.configureSubmissionPools(first.m_client, submission) == NI_INVALID_STATE);
    CHECK_TEST(api.configureCompression(first.m_client, nullptr, 0) == NI_INVALID_STATE);
    CHECK_TEST(api.backend().configureGateway(first.m_client, 0) == NI_INVALID_STATE);
    CHECK_TEST(api.connectGateway(first.m_client, options, nullptr) == NI_INVALID_STATE);
    CHECK_TEST(api.connectServiceGateway(first.m_client, 1, options, nullptr) == NI_INVALID_STATE);
    api.closeGateway(first.m_client);
    api.uninitGateway(first.m_client);
    uint64_t generation = 91;
    bool ready = true;
    CHECK_TEST(api.pollGateway(first.m_client) == NI_OK && api.gatewayState(first.m_client, generation, ready) == NI_OK &&
        !generation && !ready && api.lastGatewayError(first.m_client) == NI_INVALID_STATE);
    CHECK_TEST(api.lastGatewayError(second.m_client) == NI_INVALID_ARGUMENT &&
        !api.gatewayReady(second.m_client) && api.gatewayGeneration(second.m_client) == 0);
    return 0;
}

/** 在真实自管接收租约上核对连接前配置的校验及重试
@return 全部通过为0
*/
static int Configuration()
{
    NetSender& api = NetSender::instance();
    SenderConfigClient events;
    unsigned entropyCalls = 0;
    SenderTestClient sender;
    CHECK_TEST(api.createClient(sender.m_client) == NI_OK);
    NetSenderClient* client = sender.m_client;
    CHECK_TEST(api.prepareGateway(client) == NI_OK && api.prepareGateway(client) == NI_OK);
    CHECK_TEST(NetSender::backend().processWork().receivePayloadCapacity() >= 16440);
    CHECK_TEST(api.backend().configureGateway(client, -1) == NI_INVALID_ARGUMENT);
    CHECK_TEST(api.backend().configureGateway(client, static_cast<int32_t>(CSystem::currentProcessPid())) == NI_OK);
    CHECK_TEST(api.backend().configureGateway(client, 0) == NI_OK);
    NetConnectionPoolConfig connection;
    connection.m_progressStepBudget = 0;
    CHECK_TEST(api.configureConnectionPools(client, connection) == NI_INVALID_ARGUMENT);
    connection.m_progressStepBudget = 1;
    CHECK_TEST(api.configureConnectionPools(client, connection) == NI_OK);
    LockFreeHashMapPoolConfig requests;
    requests.initialCapacity = 2;
    requests.maximumCapacity = 1;
    CHECK_TEST(api.configureRequestPool(client, requests) == NI_INVALID_ARGUMENT);
    requests.maximumCapacity = 2;
    CHECK_TEST(api.configureRequestPool(client, requests) == NI_OK);
    NetSenderSubmissionPools submission;
    submission.m_receipts.initialCapacity = 2;
    submission.m_receipts.maximumCapacity = 1;
    CHECK_TEST(api.configureSubmissionPools(client, submission) == NI_INVALID_ARGUMENT);
    submission.m_receipts.maximumCapacity = 2;
    CHECK_TEST(api.configureSubmissionPools(client, submission) == NI_OK);
    const uint32_t types[] = {17, 257}, invalid[] = {17, 0};
    CHECK_TEST(api.configureCompression(client, types, 2) == NI_OK && api.configureCompression(client, invalid, 2) == NI_INVALID_ARGUMENT);
    CHECK_TEST(api.configureCompression(client, nullptr, 1) == NI_INVALID_ARGUMENT && api.lastGatewayError(client) == NI_INVALID_ARGUMENT);
    CHECK_TEST(api.configureDispatch(client, true) == NI_OK && api.lastGatewayError(client) == NI_OK);
    CHECK_TEST(api.configureDispatch(client, false) == NI_OK && api.configureCompression(client, nullptr, 0) == NI_OK);

    NetSenderGatewayOptions options = {};
    NetWorkClientOptions& network = options.m_network;
    network.structSize = sizeof(network);
    network.version = 1;
    network.platform = 3;
    network.capabilities = 31;
    network.maxRequests = UINT32_MAX;
    network.maxChunk = 65536;
    network.handshakeTimeoutMs = 100;
    network.device[sizeof(network.device) - 1] = 1;
    network.tls.entropyContext = &entropyCalls;
    // 以 context 计数并返回失败；非法参数应在调用随机源及写入随机字节之前被拒绝。
    network.tls.entropy = [](void* context, uint8_t*, uint32_t) -> int32_t {
        ++*static_cast<unsigned*>(context);
        return -1;
    };
    // field 用于失败诊断。自动寻址下仅当两个入口均报告参数错误且没有启动握手或推进代次时返回 true。
    const auto rejected = [&](const char* field) -> bool {
        const int32_t direct = api.connectGateway(client, options, &events);
        const int32_t directError = api.lastGatewayError(client);
        const int32_t service = api.connectServiceGateway(client, 1, options, &events);
        if (direct != NI_INVALID_ARGUMENT || directError != direct || service != NI_INVALID_ARGUMENT ||
            api.lastGatewayError(client) != service || api.gatewayGeneration(client) != 0 || entropyCalls != 0)
        {
            std::fprintf(stderr, "Invalid %s: direct=%d service=%d entropy=%u\n", field, direct, service, entropyCalls);
            return false;
        }
        return true;
    };
    network.tls.server = 1;
    CHECK_TEST(rejected("TLS role"));
    network.tls.server = 0;
    network.tls.handshakeTimeoutMs = 99;
    CHECK_TEST(rejected("short TLS timeout"));
    network.tls.handshakeTimeoutMs = 60001;
    CHECK_TEST(rejected("long TLS timeout"));
    network.tls.handshakeTimeoutMs = 0;
    network.platform = 4;
    CHECK_TEST(rejected("platform"));
    network.platform = 3;
    network.capabilities = 2;
    CHECK_TEST(rejected("required capability"));
    network.capabilities = 33;
    CHECK_TEST(rejected("unknown capability"));
    network.capabilities = 31;
    network.maxRequests = 0;
    CHECK_TEST(rejected("request limit"));
    network.maxRequests = UINT32_MAX;
    network.maxChunk = 1023;
    CHECK_TEST(rejected("small chunk"));
    network.maxChunk = 65537;
    CHECK_TEST(rejected("large chunk"));
    network.maxChunk = 65536;
    network.handshakeTimeoutMs = 99;
    CHECK_TEST(rejected("short application timeout"));
    network.handshakeTimeoutMs = 60001;
    CHECK_TEST(rejected("long application timeout"));
    network.handshakeTimeoutMs = 100;
    network.device[sizeof(network.device) - 1] = 0;
    CHECK_TEST(rejected("zero device"));
    network.device[sizeof(network.device) - 1] = 1;
    // 以 context 记录次数，安全填充 bytes 的 size 字节并返回 0；获取随机数失败返回 -1。
    network.tls.entropy = [](void* context, uint8_t* bytes, uint32_t size) -> int32_t {
        ++*static_cast<unsigned*>(context);
        return CSystem::secureRandomBytes(bytes, size) ? 0 : -1;
    };
    // 这项只验证公开参数及尚未poll即关闭；固定测试目标避免合法参数触发生产Guard。
    CHECK_TEST(api.backend().configureGateway(client, static_cast<int32_t>(CSystem::currentProcessPid())) == NI_OK);
    // 冷启动等待的真实自动接入由NetClientManagerTest隔离进程用例验证。
    const int32_t connected = api.connectServiceGateway(client, 1, options, &events);
    const int32_t connectError = api.lastGatewayError(client);
    const uint64_t generation = api.gatewayGeneration(client);
    api.uninitGateway(client);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (api.pollGateway(client) == NI_READY && std::chrono::steady_clock::now() < deadline) { CSystem::Sleep(1); }
    CHECK_TEST(api.destroyClient(sender.m_client) == NI_OK && NetSender::backend().processWork().receiveBufferCount() == 0);
    CHECK_TEST(connected == NI_OK && connectError == NI_OK && generation != 0 && entropyCalls == 1 &&
        events.m_generation == generation && events.m_error == NI_OK);
    return 0;
}

/** 限定一个真实收件槽，观察第二个客户端的背压、回滚及重试
@return 全部通过为0
*/
static int ReceiverPoolChild()
{
    NetSender& api = NetSender::instance();
    LockFreeHashMapPoolConfig one;
    one.initialCapacity = 1;
    one.maximumCapacity = 1;
    CHECK_TEST(api.backend().configureReceiverPool(one) == NI_OK);
    NetSenderReceiverConfig receiver;
    receiver.m_bytes = 17000;
    receiver.m_initial = 2;
    receiver.m_increment = 0;
    receiver.m_rounds = 0;
    CHECK_TEST(api.backend().configureReceiver(receiver) == NI_OK);
    receiver.m_bytes = 16451;
    CHECK_TEST(api.backend().configureReceiver(receiver) == NI_INVALID_ARGUMENT);
    one.initialCapacity = 2;
    CHECK_TEST(api.backend().configureReceiverPool(one) == NI_INVALID_ARGUMENT);
    SenderTestClient first, second;
    CHECK_TEST(api.createClient(first.m_client) == NI_OK && api.createClient(second.m_client) == NI_OK);
    ProcessWork& work = api.backend().processWork();
    ProcessWorkConfig components;
    // 17000 字节块在此积压额度下只公布 16439 字节载荷，比最大 NIP2 包小一字节。
    components.m_receiveMemory.m_localQueueBytes = 16716;
    CHECK_TEST(work.configure(components) && work.initReceive(17000, 2, 0, 0, 0, 0));
    const int32_t blocks = work.receiveBufferCount(), physical = work.receivePayloadCapacity();
    const std::string body(16440, 'x');
    const int32_t pid = static_cast<int32_t>(CSystem::currentProcessPid());
    const int32_t fits = work.sendResult(pid, body.data(), 16439);
    const int32_t tooLarge = work.sendResult(pid, body.data(), 16440);
    work.uninitReceive();
    CHECK_TEST(blocks == 2 && physical == 16988 && fits == PROCESS_WORK_SENT && tooLarge == PROCESS_WORK_TOO_LARGE);
    const int32_t undersized = api.prepareGateway(first.m_client);
    if (undersized != NI_BUFFER_TOO_SMALL)
    {
        std::fprintf(stderr, "undersized managed receiver prepare=%d blocks=%d payload=%d\n",
            undersized, work.receiveBufferCount(), work.receivePayloadCapacity());
    }
    CHECK_TEST(undersized == NI_BUFFER_TOO_SMALL && api.lastGatewayError(first.m_client) == NI_BUFFER_TOO_SMALL);
    CHECK_TEST(work.receiveBufferCount() == 0 && work.receivePayloadLimit() == -1 &&
        api.lastGatewayError(second.m_client) == NI_INVALID_STATE);
    CHECK_TEST(api.configureDispatch(first.m_client, false) == NI_INVALID_STATE);
    one.initialCapacity = 1;
    CHECK_TEST(api.backend().configureReceiverPool(one) == NI_OK);
    CHECK_TEST(api.backend().prepareExternalReceiver() == NI_OK && work.initReceive(17000, 2, 0, 0, 0, 0));
    CHECK_TEST(api.prepareGatewayWithMemoryProfile(nullptr) == NI_INVALID_ARGUMENT);
    const int32_t external = api.prepareGateway(first.m_client);
    CHECK_TEST(api.prepareGatewayWithMemoryProfile(first.m_client) == NI_BUFFER_TOO_SMALL &&
        api.lastGatewayError(first.m_client) == NI_BUFFER_TOO_SMALL);
    const int32_t externalBlocks = work.receiveBufferCount();
    const int32_t acceptedLimit = work.receivePayloadLimit();
    NetSenderLocalInbox inbox;
    NetSenderLocal local(inbox);
    SenderTestRawListener raw;
    SenderTlsServer tls;
    const int32_t rawStatus = local.listenRaw(CSystem::secureRandomBytesCallback, nullptr, &raw, 1);
    const int32_t tlsStatus = local.listen(SenderTlsServer::options(), &tls, 1);
    NetSenderIpcChannel channel;
    const int32_t remoteTooSmall = channel.open(pid, pid, 16440);
    const int32_t remoteExact = channel.open(pid, pid, 16439);
    channel.close();
    work.uninitReceive();
    CHECK_TEST(api.backend().externalReceiverStopped() == NI_OK);
    CHECK_TEST(external == NI_BUFFER_TOO_SMALL && externalBlocks == 2 && acceptedLimit == 16439);
    CHECK_TEST(rawStatus == NI_BUFFER_TOO_SMALL && tlsStatus == NI_BUFFER_TOO_SMALL);
    CHECK_TEST(remoteTooSmall == NET_SENDER_IPC_TOO_LARGE && remoteExact == NET_SENDER_IPC_ACCEPTED);
    components.m_receiveMemory.m_localQueueBytes = 16717;
    CHECK_TEST(work.configure(components));
    CHECK_TEST(work.configureLowMemory() && work.lowMemoryMode());
    CHECK_TEST(api.prepareGatewayWithMemoryProfile(first.m_client) == NI_OK && api.prepareGateway(first.m_client) == NI_OK);
    CHECK_TEST(work.receiveBufferCount() == 2 && work.receivePayloadCapacity() == 16988 && work.receivePayloadLimit() == 16440);
    CHECK_TEST(api.backend().configureReceiver(receiver) == NI_INVALID_STATE);
    CHECK_TEST(api.backend().configureReceiverPool(one) == NI_INVALID_STATE);
    CHECK_TEST(api.prepareGateway(second.m_client) == NI_LIMIT_EXCEEDED &&
        api.prepareGatewayWithMemoryProfile(second.m_client) == NI_LIMIT_EXCEEDED &&
        api.lastGatewayError(second.m_client) == NI_LIMIT_EXCEEDED && api.lastGatewayError(first.m_client) == NI_OK);
    CHECK_TEST(api.destroyClient(first.m_client) == NI_OK && api.prepareGateway(second.m_client) == NI_OK);
    CHECK_TEST(api.destroyClient(second.m_client) == NI_OK && NetSender::backend().processWork().receiveBufferCount() == 0);
    std::printf("RECEIVER_POOL block_payload=%d receive_limit=%d managed=%d external=%d raw=%d tls=%d retry_limit=16440\n",
        physical, acceptedLimit, undersized, external, rawStatus, tlsStatus);
    return 0;
}

/** 在单独进程中限制模块接收器，退出后其他用例继续使用各自的默认值。
@return 子进程结果；失败时输出子进程诊断
*/
static int ReceiverPool()
{
    const std::vector<std::string> args = {CSystem::currentExecutablePathUtf8(), "--receiver-pool-fixture"};
    std::string output;
    const int result = PlatformTest::runDesktopProcess(args, 15, output);
    if (result != 0)
    {
        throw SenderTestFailure(__FILE__, __LINE__, "--receiver-pool-fixture returned " + std::to_string(result) + "\n" + output, result);
    }
    return result;
}

template struct SenderTestInboxQueueInspection<&NetSenderLocalInbox::m_state,
    &SenderTestInboxQueue::m_capacityRetriesBeforeSleep, &SenderTestInboxQueue::m_capacitySleepMilliseconds,
    &SenderTestInboxQueue::m_distributedCounters, &SenderTestInboxQueue::m_cancelableReservations,
    &SenderTestInboxQueue::m_maintenanceInterval, &SenderTestInboxQueue::m_maintenanceBudget>;

/** 在静止及监听期间通过实际对象设置本地池并观察收件分配
@return 全部通过为0
*/
static int LocalPools()
{
    size_t openGrowth = 0;
    size_t queueGrowth = 0, queueMaintenance = 0, declinedGrowth = 0;
    SenderTestClient client;
    CHECK_TEST(NetSender::instance().createClient(client.m_client) == NI_OK && NetSender::instance().prepareGateway(client.m_client) == NI_OK);
    SenderTestRawListener listener;
    NetSenderLocalInbox inbox;
    NetSenderLocalInboxPools pools;
    CHECK_TEST(!pools.m_queueGrowPolicy && !pools.m_queueShrinkPolicy && !pools.m_queueDistributedCounters &&
        !pools.m_queueCancelableReservations && pools.m_queueMaintenanceInterval == 64 && pools.m_queueMaintenanceBudget == 8 &&
        pools.m_queueConsumerYieldInterval == 4096 && pools.m_queueCapacityRetriesBeforeSleep == 4096 &&
        pools.m_queueCapacitySleepMilliseconds == 1);
    pools.m_queue.initialCapacity = 1;
    pools.m_queueGrowPolicy = [](const LockFreeQueueGrowContext&) -> size_t { return 2; };
    pools.m_queue.m_onGrowth = [&queueGrowth](size_t added, uint64_t) { queueGrowth += added; };
    pools.m_queueShrinkPolicy = [&queueMaintenance](const LockFreeQueueShrinkContext&) -> LockFreeQueueShrinkDecision
    {
        ++queueMaintenance;
        LockFreeQueueShrinkDecision keep = {0, 0};
        return keep;
    };
    pools.m_queueMaintenance = 0;
    pools.m_queueMaintenanceInterval = 1;
    pools.m_queueMaintenanceBudget = 1;
    pools.m_queueCapacityRetriesBeforeSleep = 0;
    pools.m_queueCapacitySleepMilliseconds = 2;
    pools.m_queueConsumerYieldInterval = 65536;
    pools.m_queueDistributedCounters = true;
    pools.m_open.m_classes[0].initialCapacity = 0;
    pools.m_open.m_classes[0].maximumCapacity = 8;
    pools.m_open.m_classes[0].growPolicy = [](const LockFreeHashMapGrowContext&) -> size_t { return 1; };
    // 只计 OPEN 正文池的真实扩容，回调引用一直有效至 inbox 析构。
    pools.m_open.m_classes[0].m_onGrowth = [&openGrowth](size_t added, uint64_t) { openGrowth += added; };
    CHECK_TEST(inbox.configurePools(pools) == NI_OK);
    {
        NetSenderLocalInboxPools invalid = pools;
        invalid.m_queueMaintenanceInterval = 0;
        CHECK_TEST(inbox.configurePools(invalid) == NI_INVALID_ARGUMENT);
        invalid = pools;
        invalid.m_queueMaintenanceBudget = 0;
        CHECK_TEST(inbox.configurePools(invalid) == NI_INVALID_ARGUMENT);
        invalid = pools;
        invalid.m_queueConsumerYieldInterval = 65537;
        CHECK_TEST(inbox.configurePools(invalid) == NI_INVALID_ARGUMENT);
        invalid = pools;
        invalid.m_queueCapacitySleepMilliseconds = 0;
        CHECK_TEST(inbox.configurePools(invalid) == NI_INVALID_ARGUMENT);
    }
    pools.m_routes.initialCapacity = 2;
    pools.m_routes.maximumCapacity = 1;
    CHECK_TEST(inbox.configurePools(pools) == NI_INVALID_ARGUMENT);
    NetSenderLocal local(inbox);
    NetBufferPoolConfig output;
    output.m_classes[0].initialCapacity = 2;
    output.m_classes[0].maximumCapacity = 1;
    CHECK_TEST(local.configureOutputPool(output) == NI_INVALID_ARGUMENT);
    output.m_classes[0].maximumCapacity = 2;
    CHECK_TEST(local.configureOutputPool(output) == NI_OK);
    LockFreeHashMapPoolConfig peers;
    peers.initialCapacity = 2;
    peers.maximumCapacity = 1;
    CHECK_TEST(local.configurePeerPool(peers) == NI_INVALID_ARGUMENT);
    NetSenderLocalInbox linkInbox;
    NetSenderLink link(linkInbox);
    CHECK_TEST(link.configurePeerPool(peers) == NI_INVALID_ARGUMENT && link.configureRawPeerPool(peers) == NI_INVALID_ARGUMENT);
    peers.initialCapacity = 1;
    CHECK_TEST(link.configurePeerPool(peers) == NI_OK && link.configureRawPeerPool(peers) == NI_OK && local.configurePeerPool(peers) == NI_OK);
    CHECK_TEST(link.configureRawOutputPool(output) == NI_OK);
    CHECK_TEST(link.configurePoll(0, 10) == NI_INVALID_ARGUMENT && link.configurePoll(1, 0) == NI_INVALID_ARGUMENT &&
        link.configurePoll(1, 10) == NI_OK);
    LockFreeMapConfig producers;
    producers.operationRecordLimit = 3;
    CHECK_TEST(local.configureProducers(producers) == NI_OK && link.configureRawProducers(producers) == NI_OK);
    NetSenderIpcOptions ipc;
    ipc.m_prepareBlocks = -2;
    CHECK_TEST(local.configureIpcOptions(ipc) == NI_INVALID_ARGUMENT && link.configureRawIpcOptions(ipc) == NI_INVALID_ARGUMENT);
    ipc.m_prepareBlocks = 1;
    CHECK_TEST(local.configureIpcOptions(ipc) == NI_OK && link.configureRawIpcOptions(ipc) == NI_OK);
    NetInterfaceLinkPools linkPools;
    linkPools.m_controlStepBudget = 2;
    CHECK_TEST(link.configureLinkPools(linkPools) == NI_OK);
    uint32_t NetInterfaceLinkPools::* budgets[] = {
        &NetInterfaceLinkPools::m_controlStepBudget, &NetInterfaceLinkPools::m_pingIntervalMs,
        &NetInterfaceLinkPools::m_pongTimeoutMs, &NetInterfaceLinkPools::m_drainTimeoutMs
    };
    for (auto field : budgets)
    {
        NetInterfaceLinkPools invalid = linkPools;
        invalid.*field = 0;
        CHECK_TEST(link.configureLinkPools(invalid) == NI_INVALID_ARGUMENT);
    }
    NetInterfaceLinkPools invalidLink = linkPools;
    invalidLink.m_controlConnection.m_progressStepBudget = 0;
    CHECK_TEST(link.configureLinkPools(invalidLink) == NI_INVALID_ARGUMENT);
    CEncodeDecodeTlsQueueLimits ciphertext;
    CHECK_TEST(ciphertext.set(1024, 2048) && local.configureTlsQueueLimits(ciphertext) == NI_OK);
    NetSenderLocalPolicy policy;
    uint32_t NetSenderLocalPolicy::* fields[] = {&NetSenderLocalPolicy::m_inputBudget, &NetSenderLocalPolicy::m_peerSteps,
        &NetSenderLocalPolicy::m_outputBytes, &NetSenderLocalPolicy::m_processCheckMs, &NetSenderLocalPolicy::m_drainTimeoutMs,
        &NetSenderLocalPolicy::m_ackTimeoutMs, &NetSenderLocalPolicy::m_backpressureMs, &NetSenderLocalPolicy::m_pingIntervalMs,
        &NetSenderLocalPolicy::m_pongTimeoutMs, &NetSenderLocalPolicy::m_idleTimeoutMs};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i)
    {
        NetSenderLocalPolicy invalid = policy;
        invalid.*fields[i] = 0;
        CHECK_TEST(local.configurePolicy(invalid) == NI_INVALID_ARGUMENT && link.configureRawPolicy(invalid) == NI_INVALID_ARGUMENT);
    }
    policy.m_inputBudget = 1;
    CHECK_TEST(local.configurePolicy(policy) == NI_OK && link.configureRawPolicy(policy) == NI_OK);
    NetConnectionPoolConfig connection;
    connection.m_progressStepBudget = 2;
    CHECK_TEST(local.configureConnectionPools(connection) == NI_OK);
    CHECK_TEST(local.listenRaw(CSystem::secureRandomBytesCallback, nullptr, &listener, 0) == NI_INVALID_ARGUMENT);
    CHECK_TEST(local.listenRaw(CSystem::secureRandomBytesCallback, nullptr, &listener, 1) == NI_OK);
    {
        NetSenderLocal other(inbox);
        CHECK_TEST(other.listenRaw(CSystem::secureRandomBytesCallback, nullptr, &listener, 1) == NI_INVALID_STATE);
    }
    CHECK_TEST(inbox.configurePools(pools) == NI_INVALID_STATE && local.configureOutputPool(output) == NI_INVALID_STATE &&
        local.configurePeerPool(peers) == NI_INVALID_STATE && local.configureConnectionPools(connection) == NI_INVALID_STATE);
    CHECK_TEST(local.configurePolicy(policy) == NI_INVALID_STATE && local.configureTlsQueueLimits(ciphertext) == NI_INVALID_STATE &&
        local.configureProducers(producers) == NI_INVALID_STATE && local.configureIpcOptions(ipc) == NI_INVALID_STATE);
    CHECK_TEST(openGrowth == 0);
    // 发件 PID 是自己，owner 会丢弃自连接。每个留在队列里的 OPEN 占一个真实正文槽。
    uint8_t open[57] = {};
    std::memcpy(open, "NIP2", 4);
    open[7] = 1;
    open[15] = 1;
    open[16] = 1;
    open[51] = 1;
    open[56] = 0x42;
    const int32_t pid = static_cast<int32_t>(CSystem::currentProcessPid());
    for (int i = 0; i < 3; ++i)
    {
        inbox.receive(pid, reinterpret_cast<const char*>(open), sizeof(open), static_cast<MessageType>(NET_SENDER_LOCAL_MESSAGE));
    }
    CHECK_TEST(openGrowth == 3 && queueGrowth >= 2 && queueGrowth % 2 == 0);
    const size_t beforePoll = queueMaintenance;
    CHECK_TEST(local.poll() && queueMaintenance > beforePoll);
    for (int i = 0; i < 2; ++i)
    {
        inbox.receive(pid, reinterpret_cast<const char*>(open), sizeof(open), static_cast<MessageType>(NET_SENDER_LOCAL_MESSAGE));
    }
    CHECK_TEST(openGrowth == 4 && local.peerCount() == 0);
    {
        // 同时保持原箱活动。第二个箱仅在自身真实队列满时拒绝增长。
        NetSenderLocalInbox second;
        NetSenderLocalInboxPools limited;
        limited.m_queue.initialCapacity = 1;
        limited.m_queueCancelableReservations = true;
        limited.m_queueGrowPolicy = [&declinedGrowth](const LockFreeQueueGrowContext&) -> size_t { ++declinedGrowth; return 0; };
        CHECK_TEST(second.configurePools(limited) == NI_OK);
        NetSenderLocal secondLocal(second);
        CHECK_TEST(secondLocal.listenRaw(CSystem::secureRandomBytesCallback, nullptr, &listener, 1) == NI_OK);
        CHECK_TEST(SenderTestInboxQueueMatches(inbox, pools));
        CHECK_TEST(SenderTestInboxQueueMatches(second, limited));
        const size_t originalGrowth = queueGrowth;
        for (unsigned i = 0; i < 3; ++i)
        {
            second.receive(pid, reinterpret_cast<const char*>(open), sizeof(open), static_cast<MessageType>(NET_SENDER_LOCAL_MESSAGE));
        }
        CHECK_TEST(declinedGrowth > 0 && queueGrowth == originalGrowth && secondLocal.poll());
    }
    local.shutdown();
    CHECK_TEST(local.peerCount() == 0 && listener.m_events == 0);
    {
        NetSenderLocal raw(inbox);
        CHECK_TEST(raw.configurePeerPool(peers) == NI_OK && raw.listenRaw(CSystem::secureRandomBytesCallback, nullptr, &listener) == NI_OK);
        CHECK_TEST(raw.poll() && raw.peerCount() == 0 && listener.m_events == 0);
    }
    // TLS 与透明监听共用预热语义，原始初值大于上限的配置已在上方单独拒绝。
    SenderTlsServer tlsListener;
    NetSenderLocalInbox tlsInbox;
    NetSenderLocal tlsLocal(tlsInbox);
    tlsListener.m_local = &tlsLocal;
    peers.initialCapacity = 0;
    CHECK_TEST(tlsLocal.configurePeerPool(peers) == NI_OK && tlsLocal.listen(SenderTlsServer::options(), &tlsListener) == NI_OK);
    CHECK_TEST(tlsLocal.poll() && tlsLocal.peerCount() == 0 && !tlsListener.m_error);
    tlsLocal.shutdown();

    // 先导入已经撤销的代次，下一轮应立即处理排在后面的合法 OPEN。
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    NetSenderLocalInbox scheduled;
    NetSenderLocalInboxPools budget;
    budget.m_importBudget = 1;
    CHECK_TEST(scheduled.configurePools(budget) == NI_OK);
    unsigned openAttempts = 0;
    NetSenderLocal owner(scheduled);
    // 只有合法 OPEN 才请求新的本地代次。记录这一次后结束建连，避免为测试 PID 打开 IPC。
    const auto observeOpen = [](void* context, uint8_t*, uint32_t) -> int32_t
    {
        ++*static_cast<unsigned*>(context);
        return -1;
    };
    CHECK_TEST(owner.listenRaw(observeOpen, &openAttempts, &listener, 1) == NI_OK);
    uint8_t retired[16] = {1};
    CHECK_TEST((scheduled.*netInboxTestMember(NetInboxTestAllow()))(retired, 101, 1, nullptr) == NI_OK);
    const uint8_t payload = 0x5a;
    uint8_t bytes[57] = {};
    uint32_t written = 0;
    NetSenderLocalPacketView packet = {};
    packet.m_kind = NET_LOCAL_DATA;
    packet.m_source[0] = 77;
    packet.m_target[0] = retired[0];
    packet.m_packet = 1;
    packet.m_data = &payload;
    packet.m_size = 1;
    CHECK_TEST(NetSenderLocalPacket::encode(packet, bytes, sizeof(bytes), written) == NI_OK);
    scheduled.receive(101, reinterpret_cast<const char*>(bytes), written, static_cast<MessageType>(NET_SENDER_LOCAL_MESSAGE));
    (scheduled.*netInboxTestMember(NetInboxTestRemove()))(retired);
    packet.m_kind = NET_LOCAL_OPEN;
    packet.m_target[0] = 0;
    CHECK_TEST(NetSenderLocalPacket::encode(packet, bytes, sizeof(bytes), written) == NI_OK);
    const int32_t openPid = pid == 102 ? 103 : 102;
    scheduled.receive(openPid, reinterpret_cast<const char*>(bytes), written, static_cast<MessageType>(NET_SENDER_LOCAL_MESSAGE));

    execution.beginLocal();
    CHECK_TEST(owner.poll() && openAttempts == 0);
    const uint32_t pendingWait = execution.remainingWaitMs(60000);
    std::printf("SENDER_INBOX_RETIRED_PREFIX pending_wait=%u\n", pendingWait);
    CHECK_TEST(pendingWait == 0);
    execution.beginLocal();
    CHECK_TEST(owner.poll() && openAttempts == 1);
    execution.beginLocal();
    CHECK_TEST(owner.poll() && openAttempts == 1);
    const uint32_t idleWait = execution.remainingWaitMs(60000);
    std::printf("SENDER_INBOX_RETIRED_PREFIX open_attempts=%u idle_wait=%u\n", openAttempts, idleWait);
    CHECK_TEST(idleWait == 60000);
    return 0;
}

/** 核对未握手的票据失败诊断、输出写回和相邻只读查询
@return 全部通过为0
*/
static int Tickets()
{
    NetSender& api = NetSender::instance();
    SenderTestClient sender;
    CHECK_TEST(api.createClient(sender.m_client) == NI_OK);
    NetSenderClient* client = sender.m_client;
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_DATA;
    frame.m_productId = 7;
    frame.m_requestId = 31;
    frame.m_messageType = 11;
    uint64_t ticket = 91, id = 91;
    CHECK_TEST(api.beginRequest(client, 7, 11, 1000, id) == NI_INVALID_STATE && id == 0);
    CHECK_TEST(api.beginSendRequest(nullptr, 1, nullptr, 0, ticket) == NI_INVALID_ARGUMENT && ticket == 0);
    ticket = 91;
    CHECK_TEST(api.beginSendData(nullptr, frame, ticket) == NI_INVALID_ARGUMENT && ticket == 0);
    uint64_t payload = 23;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&payload);
    CHECK_TEST(api.beginSendRequest(client, 1, bytes, sizeof(payload), payload) == NI_INVALID_ARGUMENT && payload == 23);
    CHECK_TEST(api.lastGatewayError(client) == NI_INVALID_ARGUMENT);
    CHECK_TEST(api.beginSendData(client, frame, frame.m_requestId) == NI_INVALID_ARGUMENT && frame.m_requestId == 31);
    frame.m_payload = bytes;
    frame.m_payloadSize = sizeof(payload);
    CHECK_TEST(api.beginSendData(client, frame, payload) == NI_INVALID_ARGUMENT && payload == 23);
    ticket = 91;
    CHECK_TEST(api.beginSendRequest(client, 1, bytes, sizeof(payload), ticket) == NI_INVALID_STATE && !ticket && payload == 23);
    ticket = 91;
    CHECK_TEST(api.beginSendData(client, frame, ticket) == NI_INVALID_STATE && !ticket && frame.m_requestId == 31);
    CHECK_TEST(api.sendResult(client, 91) == NI_NOT_FOUND && api.lastGatewayError(client) == NI_INVALID_STATE);
    CHECK_TEST(api.postData(client, frame) == NI_INVALID_STATE && api.postRequest(client, 1, bytes, sizeof(payload)) == NI_INVALID_STATE);
    CHECK_TEST(!api.gatewayReady(client) && api.gatewayGeneration(client) == 0 && api.pollGateway(client) == NI_OK);
    return 0;
}

/** 收敛本测试独占的外部接收器并归还声明
@param [in] receiver 本测试进程内已声明的接收器
*/
static void StopExternal(ProcessWork* receiver)
{
    receiver->uninitReceive();
    NetSender::backend().externalReceiverStopped();
}

/** 以真实共享内存检验 16452 字节接收块边界和外部所有权
@return 全部通过为0
*/
static int ExternalReceiver()
{
    NetSender& api = NetSender::instance();
    ProcessWork& receiver = NetSender::backend().processWork();
    const int32_t sizes[] = {16451, 16452};
    for (size_t i = 0; i < 2; ++i)
    {
        CHECK_TEST(api.backend().prepareExternalReceiver() == NI_OK);
        std::unique_ptr<ProcessWork, decltype(&StopExternal)> guard(&receiver, &StopExternal);
        CHECK_TEST(api.backend().prepareExternalReceiver() == NI_OK && receiver.receiveBufferCount() == 0);
        CHECK_TEST(receiver.initReceive(sizes[i], 4) && receiver.receivePayloadCapacity() == sizes[i] - 12);
        CHECK_TEST(api.backend().externalReceiverStopped() == NI_INVALID_STATE);
        SenderTestClient sender;
        CHECK_TEST(api.createClient(sender.m_client) == NI_OK);
        const int32_t expected = i == 0 ? NI_BUFFER_TOO_SMALL : NI_OK;
        CHECK_TEST(api.prepareGateway(sender.m_client) == expected && api.lastGatewayError(sender.m_client) == expected);
        CHECK_TEST(api.destroyClient(sender.m_client) == NI_OK && receiver.receiveBufferCount() == 4);
        receiver.uninitReceive();
        CHECK_TEST(api.backend().externalReceiverStopped() == NI_OK && receiver.receiveBufferCount() == 0);
        guard.release();
    }
    return 0;
}

/** 检查桌面执行者、指针位宽和随机接口的输入输出边界
@return 全部通过为0
*/
static int Utilities()
{
    CHECK_TEST(NetSender::configureWorkers(0) == NI_INVALID_ARGUMENT && NetSender::configureWorkers(1) == NI_OK &&
        NetSender::configureWorkers(2) == NI_NOT_SUPPORTED && NetSender::configureWorkers(UINT32_MAX) == NI_NOT_SUPPORTED);
    CHECK_TEST(NetSender::pointerBytes() == sizeof(void*) && NetSender::randomBytes(nullptr, 0) == NI_OK &&
        NetSender::randomBytes(nullptr, 1) == NI_INVALID_ARGUMENT);
    std::vector<uint8_t> bytes(8195, 0x89);
    CHECK_TEST(NetSender::randomBytes(bytes.data() + 1, 8193) == NI_INVALID_ARGUMENT && bytes == std::vector<uint8_t>(8195, 0x89));
    CHECK_TEST(NetSender::randomBytes(bytes.data() + 1, 8192) == NI_OK && bytes.front() == 0x89 && bytes[8193] == 0x89);
    return 0;
}

/** 通过正常的客户端创建、直连通道和服务工厂验证各自配置回调
@return 全部通过为0
*/
static int DesktopCallbacks()
{
    int calls = 0;
    NetSenderDesktopConfig config;
    CHECK_TEST(!config.m_context && !config.m_configure && !config.m_configureDirect && !config.m_configureService);
    config.m_context = &calls;
    SenderTestClient client;
    // 每次创建在真实配置表上逐步验证失败的回滚；重试仍可使用同一个空输出参数。
    config.m_configure = [](void* context, NetClientSession& session, NetSenderDispatch& dispatch,
        NetSenderLocalInbox& inbox) -> int32_t {
        int& round = *static_cast<int*>(context);
        ++round;
        if (round == 1) { return NI_TIMEOUT; }
        if (round == 2) { return NI_READY; }
        if (round == 3) { throw std::bad_alloc(); }
        if (round == 4) { throw std::runtime_error("configuration"); }
        const int32_t sessionResult = session.configurePayloadRetention(0);
        if (sessionResult != NI_OK) { return sessionResult; }
        const int32_t dispatchResult = dispatch.configurePollBudgets(1, 4096);
        if (dispatchResult != NI_OK) { return dispatchResult; }
        NetSenderLocalInboxPools pools;
        pools.m_queue.initialCapacity = 4;
        return inbox.configurePools(pools);
    };
    NetSenderBackend& backend = NetSender::backend();
    CHECK_TEST(backend.createClient(client.m_client, config) == NI_TIMEOUT && !client.m_client);
    CHECK_TEST(backend.createClient(client.m_client, config) == NI_INVALID_STATE && !client.m_client);
    CHECK_TEST(backend.createClient(client.m_client, config) == NI_NO_MEMORY && !client.m_client);
    CHECK_TEST(backend.createClient(client.m_client, config) == NI_INVALID_STATE && !client.m_client);
    CHECK_TEST(backend.createClient(client.m_client, config) == NI_OK && client.m_client && calls == 5);
    CHECK_TEST(backend.createClient(client.m_client, config) == NI_INVALID_ARGUMENT && calls == 5);
    CHECK_TEST(NetSender::instance().prepareGateway(client.m_client) == NI_OK && calls == 5);

    // 运输层复制配置表；通过返回特定错误在实际连接之前终止本次测试。
    config.m_configureDirect = [](void* context, NetSenderLocal& local) -> int32_t {
        ++*static_cast<int*>(context);
        NetSenderLocalPolicy policy;
        policy.m_peerSteps = 2;
        return local.configurePolicy(policy) == NI_OK ? NI_TIMEOUT : NI_INVALID_ARGUMENT;
    };
    config.m_configureService = [](void* context, NetSenderLink& link) -> int32_t {
        ++*static_cast<int*>(context);
        return link.configurePoll(2, 500) == NI_OK ? NI_CANCELLED : NI_INVALID_ARGUMENT;
    };
    const int32_t pid = static_cast<int32_t>(CSystem::currentProcessPid());
    NetSenderLocalInbox inbox;
    SenderTestRawListener listener;
    NetSenderClientChannel channel(inbox, pid, config);
    NetSenderGatewayTransportFactory factory(inbox, pid, config);
    config.m_configureDirect = nullptr;
    config.m_configureService = nullptr;
    uint64_t peer = 91;
    NetConnectionPoolConfig connection;
    CHECK_TEST(channel.configureConnectionPools(connection) == NI_OK);
    const NetInterfaceTlsOptions tls = {};
    // 参数错误时先清空输出，不得调用直连配置；同一个通道随后仍可正常尝试连接。
    const char* invalidAddresses[] = {nullptr, ""};
    for (const char* address : invalidAddresses)
    {
        peer = 91;
        CHECK_TEST(channel.connect(address, 1, tls, &listener, peer) == NI_INVALID_ARGUMENT && peer == 0 && calls == 5);
    }
    const uint32_t invalidPorts[] = {0, 65536, UINT32_MAX};
    for (uint32_t port : invalidPorts)
    {
        peer = 91;
        CHECK_TEST(channel.connect("local", port, tls, &listener, peer) == NI_INVALID_ARGUMENT && peer == 0 && calls == 5);
    }
    CHECK_TEST(channel.connect("local", 65535, tls, &listener, peer) == NI_TIMEOUT && peer == 0 && calls == 6);

    const NetInterfaceLinkOptions options = {};
    // 固定PID是受控诊断直达入口，仍须真实TLS认证；不能再读取已移除的Manager进程租约。
    for (int round = 0; round < 3; ++round)
    {
        std::unique_ptr<NetGatewayTransport> transport(factory.create());
        peer = 91;
        CHECK_TEST(transport->connect("local", 1, options, &listener, peer) == NI_CANCELLED && peer == 0 && calls == 7 + round);
        transport->shutdown();
    }
    // 两类运输配置回调分别验证取消、非法正值和两类异常，不能只用createClient回调代替。
    const int32_t expected[] = {NI_CANCELLED, NI_INVALID_STATE, NI_NO_MEMORY, NI_INVALID_STATE};
    for (int mode = 0; mode != 4; ++mode)
    {
        int callbackState[] = {mode, 0};
        NetSenderDesktopConfig failures;
        failures.m_context = callbackState;
        /** 在真实Local配置入口注入本场景结果；不创建物理通道
        @param [in,out] context 场景编号与调用计数
        @param [in,out] local 本次运输实例
        @return 取消或非法正值；异常由真实运输适配器映射
        */
        failures.m_configureDirect = [](void* context, NetSenderLocal& local) -> int32_t {
            int* values = static_cast<int*>(context);
            ++values[1];
            NetSenderLocalPolicy policy;
            policy.m_peerSteps = 2;
            if (local.configurePolicy(policy) != NI_OK) { return NI_INVALID_ARGUMENT; }
            if (values[0] == 0) { return NI_CANCELLED; }
            if (values[0] == 1) { return NI_READY; }
            if (values[0] == 2) { throw std::bad_alloc(); }
            throw std::runtime_error("direct transport configuration");
        };
        /** 在真实Link配置入口注入同组边界；服务路径必须独立通过
        @param [in,out] context 场景编号与调用计数
        @param [in,out] link 本次服务运输实例
        @return 取消或非法正值；异常由真实服务适配器映射
        */
        failures.m_configureService = [](void* context, NetSenderLink& link) -> int32_t {
            int* values = static_cast<int*>(context);
            ++values[1];
            if (link.configurePoll(2, 500) != NI_OK) { return NI_INVALID_ARGUMENT; }
            if (values[0] == 0) { return NI_CANCELLED; }
            if (values[0] == 1) { return NI_READY; }
            if (values[0] == 2) { throw std::bad_alloc(); }
            throw std::runtime_error("service transport configuration");
        };
        NetSenderLocalInbox isolated;
        NetSenderClientChannel direct(isolated, pid, failures);
        peer = 91;
        CHECK_TEST(direct.connect("local", 1, tls, &listener, peer) == expected[mode] &&
            peer == 0 && callbackState[1] == 1 && !isolated.active() && listener.m_events == 0);
        direct.shutdown();
        NetSenderGatewayTransportFactory serviceFactory(isolated, pid, failures);
        std::unique_ptr<NetGatewayTransport> service(serviceFactory.create());
        CHECK_TEST(service.get() != nullptr);
        peer = 91;
        CHECK_TEST(service->connect("local", 1, options, &listener, peer) == expected[mode] &&
            peer == 0 && callbackState[1] == 2 && !isolated.active() && listener.m_events == 0);
        service->shutdown();
        CHECK_TEST(!isolated.active());
    }
    CHECK_TEST(listener.m_events == 0);
    return 0;
}

/** 检查生产者表在打开当前进程映射时生效，然后核对一条真实的异步 IPC 交付
@return 全部通过为0
*/
static int IpcProducer()
{
    SenderTestReceipt receipt;
    ProcessWork& receiver = NetSender::backend().processWork();
    CHECK_TEST(receiver.addProcessReceiveCallback(&receipt));
    // 清理回调表和接收线程后，借用的 receipt 才能析构。
    const auto stop = [](ProcessWork* process) { process->uninitReceive(); };
    std::unique_ptr<ProcessWork, decltype(stop)> guard(&receiver, stop);
    CHECK_TEST(receiver.initReceive(16452, 4));
    const int32_t pid = static_cast<int32_t>(CSystem::currentProcessPid());
    NetSenderIpcChannel channel;
    LockFreeMapConfig producers;
    producers.operationRecordLimit = 0;
    CHECK_TEST(channel.configureProducers(producers) == NET_SENDER_IPC_ACCEPTED);
    producers.operationRecordLimit = 3;
    CHECK_TEST(channel.open(pid, pid, 3) == NET_SENDER_IPC_UNAVAILABLE);
    CHECK_TEST(channel.configureProducers(producers) == NET_SENDER_IPC_ACCEPTED);
    NetSenderIpcOptions options;
    options.m_reservePercent = 91;
    CHECK_TEST(channel.configureOptions(options) == NET_SENDER_IPC_INVALID);
    options.m_reservePercent = 0;
    options.m_reserveBytes = 0;
    options.m_prepareBlocks = 5;
    CHECK_TEST(channel.configureOptions(options) == NET_SENDER_IPC_ACCEPTED);
    CHECK_TEST(channel.open(pid, pid, 3) == NET_SENDER_IPC_RESOURCE);
    options.m_prepareBlocks = -1;
    options.m_preparePayloads = true;
    CHECK_TEST(channel.configureOptions(options) == NET_SENDER_IPC_ACCEPTED);
    CHECK_TEST(channel.open(pid, pid, 3) == NET_SENDER_IPC_ACCEPTED);
    CHECK_TEST(channel.configureProducers(producers) == NET_SENDER_IPC_INVALID && channel.configureOptions(options) == NET_SENDER_IPC_INVALID);
    const uint8_t payloads[][3] = {{'N', 0, 'S'}, {'E', 'N', 'D'}};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    // 同一线程、同一通道按 FIFO 发布数据和结束标记。只重试尚未发布的返回值。
    for (const auto& payload : payloads)
    {
        CHECK_TEST(std::chrono::steady_clock::now() < deadline);
        int32_t sent = channel.trySend(payload, sizeof(payload), NET_SENDER_LOCAL_MESSAGE);
        while (NetSenderIpcChannel::retryable(sent) && std::chrono::steady_clock::now() < deadline)
        {
            CHECK_TEST(sent == NET_SENDER_IPC_RESOURCE || sent == NET_SENDER_IPC_BUSY || sent == NET_SENDER_IPC_CAPACITY);
            CSystem::Sleep(1);
            CHECK_TEST(std::chrono::steady_clock::now() < deadline);
            sent = channel.trySend(payload, sizeof(payload), NET_SENDER_LOCAL_MESSAGE);
        }
        CHECK_TEST(std::chrono::steady_clock::now() < deadline);
        if (sent != NET_SENDER_IPC_ACCEPTED)
        {
            throw SenderTestFailure(__FILE__, __LINE__, "IPC trySend returned " + std::to_string(sent) + " before delivery");
        }
    }
    while (std::chrono::steady_clock::now() < deadline)
    {
        const int received = receipt.m_status.load();
        if (received < 0 || received == 2) { break; }
        CSystem::Sleep(1);
    }
    CHECK_TEST(receipt.m_status.load() == 2 && channel.flushNotifications() == NET_SENDER_IPC_ACCEPTED &&
        channel.pendingNotifications() == 0 && std::chrono::steady_clock::now() < deadline);
    channel.close();
    guard.reset();
    CHECK_TEST(receipt.m_status.load() == 2 && receiver.receiveBufferCount() == 0);
    return 0;
}

/** 按稳定编号选择用例，返回库测试调度器的退出码
@param [in] argc 参数个数
@param [in] argv 命令行参数
@return 全部通过为0，断言失败为1，参数错误为2
*/
int main(int argc, char** argv)
try
{
    if (argc == 2 && std::strcmp(argv[1], "--receiver-pool-fixture") == 0)
    {
        return ReceiverPoolChild();
    }
    if (argc == 2 && std::strcmp(argv[1], "--legacy-fixture") == 0)
    {
        return SenderLegacyRegistrationChild();
    }
    if (argc == 3 && std::strcmp(argv[1], "--tls-fixture") == 0)
    {
        return SenderTlsChild(argv[2]);
    }
    if (argc == 3 && std::strcmp(argv[1], "--channel-fixture") == 0)
    {
        return SenderChannelChild(argv[2]);
    }
    if (argc == 3 && std::strcmp(argv[1], "--prepared-local-child") == 0)
    {
        const char* cursor = argv[2];
        unsigned pid = 0;
        if (!PlatformTest::caseNumber(cursor, INT32_MAX, pid) || *cursor != 0)
        {
            return 2;
        }
        return SenderPreparedLocalChild(static_cast<int32_t>(pid));
    }
    if (argc == 2 && std::strcmp(argv[1], "--benchmark") == 0)
    {
        return Benchmark();
    }
#if defined(_MSC_VER)
#pragma execution_character_set("utf-8")
#endif
    const SenderTestCase cases[] = {
        {kSenderPackets, false, "数据包", "固定头及二进制正文逐字节相符", Packets, "DATA #0x100000002，正文 11 00 FF，零目标和截断报文", false},
        {kSenderWindow, false, "累计窗口", "重复确认不重复释放", Window, "发布 1、2，确认 3、1、1、2，接收 2、1、1、2", false},
        {kSenderClient, false, "静止客户端", "重复创建保留句柄，销毁清空", Client, "空客户端、同一已占用句柄与空回收", false},
        {kSenderRepeated, true, "连续窗口", "4096 轮均保持连续编号", RepeatedOperations, "连续发布、接收、重复接收和累计确认，同步推进单一窗口", false},
        {kSenderPacketLimits, false, "控制包和容量", "三个控制头正确，最大正文两端哨兵保留", PacketLimits, "OPEN/ACK/END、16384 字节 DATA、相邻及重叠缓冲区", false},
        {kSenderUnprepared, false, "准备前配置", "返回状态错误，诊断按实例隔离", Unprepared, "两个未准备的客户端及空配置", true},
        {kSenderConfiguration, false, "客户端配置", "错误参数可更正重试，销毁后接收器停止", Configuration, "PID、派发、池上限、压缩类型及直连和服务握手参数", true},
        {kSenderReceiverPool, false, "共享接收器", "两块接收区，一个注册槽，归还后可复用", ReceiverPool, "两个 17000 字节接收块、单个注册槽、16439/16440 字节消息", false},
        {kSenderLocalPools, false, "本机收件预算", "每轮消费一个 OPEN，四次增长，无业务事件；撤销代次后立即续轮，队空可休眠", LocalPools, "单槽 peer 池、两种运输、分批 OPEN、独立队列策略、单项导入预算", true},
        {kSenderTickets, false, "交付票据", "重叠输入保留，独立失败输出清零", Tickets, "未连接客户端、请求和交付票据、重叠及独立输出", true},
        {kSenderExternalReceiver, false, "外部接收器", "只接纳足够大的接收块，客户端退出保留宿主资源", ExternalReceiver, "宿主持有的接收器、未启动和不同容量的接收块", true},
        {kSenderUtilities, false, "公共工具", "位宽正确，随机数据只写合法范围", Utilities, "空操作、8192 字节随机输出和非法长度", false},
        {kSenderServiceConfiguration, false, "服务配置", "独立实例使用各自的配置，启动错误可观察", SenderServiceConfiguration, "单槽代理、并发 RPC、29 毫秒取消期限及独立实例", false},
        {kSenderGatewayConfiguration, false, "网关配置", "逐字段校验，配置失败保留原回调", SenderGatewayConfiguration, "131072 字节窗口、压缩配置、登记截止前及到期轮询", false},
        {kSenderDesktopCallbacks, false, "桌面配置回调", "创建失败可重试，运输复制配置并逐代调用", DesktopCallbacks, "两种异常、负值、非法正值和两个真实运输工厂", true},
        {kSenderIpcProducer, false, "IPC 交付", "发送到本进程的消息到达一次，二进制正文完整", IpcProducer, "本进程生产者表、实际接收器、含零字节的消息和有序结束标记", false},
        {kSenderTlsNegotiation, false, "直接 TLS 协商", "收到完整 RPC、事件及流确认，两张交付票据各消费一次", SenderTlsNegotiation, "独立 IPC/TLS 子进程，PING/PONG、4096 字节 RPC、紧凑事件、DATA 及重连", false},
        {kSenderLegacyCompatibility, false, "旧接口封包和分发", "正常输入保留标识和嵌零正文，非法输入无通知", SenderLegacyCompatibility, "旧接口封包及回调、空正文、缺字段及二进制数据", false},
        {kSenderWaitingBoundaries, false, "运输等待截止", "固定总期限、唯一终态及实例隔离", SenderWaitingBoundaries, "Direct/Service受控99/100/101毫秒边界，回调耗时、晚到许可和两实例", false},
        {kSenderPreparedLocal, false, "准备后真实TLS连接", "动态TLS配置已复制，物理尝试只消费一次，收件箱可复用", SenderPreparedLocal, "双进程零池及单槽池、失效PID、二进制事件回显和唯一关闭", false}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        if (cases[i].id != i + 1 || !cases[i].run || !*cases[i].name || !*cases[i].expected || !*cases[i].input)
        {
            std::fprintf(stderr, "Invalid NetSenderTest registration at %u\n", static_cast<unsigned>(i));
            return 2;
        }
    }
    if (argc == 3 && std::strcmp(argv[1], "--client-fixture") == 0)
    {
        const char* cursor = argv[2];
        unsigned id = 0;
        if (!PlatformTest::caseNumber(cursor, kSenderPreparedLocal, id) || *cursor != 0 ||
            !cases[id - 1].isolatedClient)
        {
            return 2;
        }
        return cases[id - 1].run();
    }
    std::vector<std::string> argsUtf8;
    if (!CSystem::commandArguments(argc, argv, argsUtf8)) { return 2; }
    std::vector<char*> selectors(1, argv[0]);
    std::string output, selection, purpose;
    for (size_t i = 0; i < argsUtf8.size(); ++i)
    {
        const std::string& arg = argsUtf8[i];
        if (arg == "--purpose" || arg.compare(0, 10, "--purpose=") == 0)
        {
            if (!purpose.empty()) { std::fputs("Duplicate --purpose\n", stderr); return 2; }
            if (arg == "--purpose")
            {
                if (++i == argsUtf8.size()) { std::fputs("Missing --purpose value\n", stderr); return 2; }
                purpose = argsUtf8[i];
            }
            else { purpose = arg.substr(10); }
            if (purpose != "preliminary" && purpose != "development" && purpose != "formal")
            {
                std::fputs("Expected --purpose preliminary, development or formal\n", stderr);
                return 2;
            }
        }
        else if (arg == "--output" || arg.compare(0, 9, "--output=") == 0)
        {
            if (!output.empty()) { std::fputs("Duplicate --output\n", stderr); return 2; }
            if (arg == "--output")
            {
                if (++i == argsUtf8.size() || argsUtf8[i].compare(0, 2, "--") == 0) { std::fputs("Missing --output directory\n", stderr); return 2; }
                output = argsUtf8[i];
            }
            else { output = arg.substr(9); }
            if (output.empty()) { std::fputs("Empty --output directory\n", stderr); return 2; }
        }
        else
        {
            selectors.push_back(&argsUtf8[i][0]);
            if (!selection.empty()) { selection += ' '; }
            selection += arg;
        }
    }
    NetSenderTestReport report(output, selection.empty() ? "--all" : selection, purpose.empty() ? "development" : purpose);
    // 每项异常归到其稳定编号，剩余独立场景继续执行。
    const auto run = [&report](const SenderTestCase& item) -> int {
        if (!report.start(item))
        {
            std::printf("case %u not run: batch stopped\n", item.id);
            return kSenderTestCancelled;
        }
#ifdef _MSC_VER
        std::printf("[%u] %s -- %s\n", item.id, CStringManager::Utf8ToAnsi(item.name).c_str(), CStringManager::Utf8ToAnsi(item.expected).c_str());
#else
        std::printf("[%u] %s -- %s\n", item.id, item.name, item.expected);
#endif
        std::fflush(stdout);
        const uint64_t started = NetInterface::monotonicMilliseconds();
        int code = 1;
        std::string diagnostic;
        try
        {
            if (item.isolatedClient)
            {
                // 父进程持有报告。夹具必须在截止前完成用例及析构，超时由宿主归还该进程的资源。
                const std::vector<std::string> args = {CSystem::currentExecutablePathUtf8(), "--client-fixture",
                    std::to_string(item.id)};
                std::string childOutput;
                code = PlatformTest::runDesktopProcess(args, 15, childOutput);
                if (code != 0)
                {
                    diagnostic = "Client fixture " + std::to_string(item.id) + " failed (15 second limit). " + childOutput;
                }
                else if (!childOutput.empty())
                {
                    std::fputs(childOutput.c_str(), stdout);
                }
            }
            else
            {
                code = item.run();
            }
        }
        catch (const SenderTestFailure& error) { code = error.m_code; diagnostic = error.what(); }
        catch (const std::exception& error) { diagnostic = error.what(); }
        catch (...) { diagnostic = "Unknown exception in case " + std::to_string(item.id); }
        const bool cancelled = item.id == kSenderRepeated && code == kSenderTestCancelled && diagnostic.empty();
        if (cancelled) { diagnostic = "Batch stopped during the window test"; }
        if (!diagnostic.empty()) { std::fprintf(stderr, "%s\n", diagnostic.c_str()); }
        report.finish(item, code, cancelled, NetInterface::monotonicMilliseconds() - started, diagnostic);
        return code;
    };
    int result;
    if (selectors.size() == 1 || (selectors.size() == 2 && std::strcmp(selectors[1], "--all") == 0))
    {
        char instant[] = "--instant", stress[] = "--stress";
        char* args[] = {argv[0], instant};
        const int first = LibraryCaseSelection::run(2, args, cases, run);
        args[1] = stress;
        const int second = LibraryCaseSelection::run(2, args, cases, run);
        result = first != 0 ? first : second;
    }
    else { result = LibraryCaseSelection::run(static_cast<int>(selectors.size()), selectors.data(), cases, run); }
    report.complete(cases, sizeof(cases) / sizeof(cases[0]));
    return result;
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
catch (...)
{
    std::fputs("Unknown exception in NetSenderTest\n", stderr);
    return 1;
}