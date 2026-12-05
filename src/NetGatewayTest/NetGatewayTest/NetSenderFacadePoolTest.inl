#pragma once
#include "NetGatewaySuiteCases.h"
#include "NetTestTlsCertificates.h"
#include "CSystem/CSystemAPI.h"
#include <cstring>
#include <stdexcept>

template<class Sender, class Client>
void NetSenderFacadePoolTest<Sender, Client>::run()
{
    // 条件来自公开契约；每个等待轮次都通过 runner 的取消及期限检查。
    // condition 为独立预期，message 为借用错误说明；无返回值，先检查总期限，再对失败抛出异常。
    const auto require = [](bool condition, const char* message)
    {
        netTestCheckpoint();
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    };
    Sender& sender = Sender::instance();
    NetSenderFacadePoolSink sink;
    NetPeerEndpointRouter gateway(&sink);
    NetSenderFacadePoolListener events[2];
    std::atomic<size_t> requestGrowth[2];
    std::atomic<size_t> submissionGrowth[2];
    std::atomic<uint32_t> entropyCalls(0);
    Client* clients[2] = {};
    // 收尾不执行可能抛出的 checkpoint；观察者及增长计数一直保留到拥有对象销毁。
    // 无参数、无返回值；排空并销毁仍存活的两个客户端，再停止本场景网关。
    const auto cleanup = [&]()
    {
        for (uint32_t index = 0; index < 2; ++index)
        {
            if (clients[index] != nullptr)
            {
                sender.closeGateway(clients[index]);
                while (sender.pollGateway(clients[index]) == NI_READY)
                {
                    gateway.poll();
                    CSystem::sleepPrecise(1);
                }
                while (sender.destroyClient(clients[index]) != NI_OK)
                {
                    sender.pollGateway(clients[index]);
                    gateway.poll();
                    CSystem::sleepPrecise(1);
                }
            }
        }
        gateway.shutdown();
    };
    try
    {
        NetInterfaceTlsOptions tls = {};
        tls.server = 1;
        tls.certificate = reinterpret_cast<const uint8_t*>(mbedtls_test_srv_crt_rsa_sha256_pem);
        tls.certificateSize = static_cast<uint32_t>(mbedtls_test_srv_crt_rsa_sha256_pem_len);
        tls.privateKey = reinterpret_cast<const uint8_t*>(mbedtls_test_srv_key_rsa_pem);
        tls.privateKeySize = static_cast<uint32_t>(mbedtls_test_srv_key_rsa_pem_len);
        tls.handshakeTimeoutMs = 5000;
        require(gateway.listen("127.0.0.1", 0, tls) == NI_OK, "facade pool TLS listen");
        uint64_t service = 0;
        require(gateway.addService(101, false, 8, service) == NI_OK, "facade pool service");
        NetSenderGatewayOptions options = {};
        options.m_network.structSize = sizeof(options.m_network);
        options.m_network.version = 1;
        options.m_network.address = "127.0.0.1";
        options.m_network.port = gateway.localPort();
        options.m_network.platform = 1;
        options.m_network.capabilities = 7;
        options.m_network.maxRequests = 8;
        options.m_network.maxChunk = 4096;
        options.m_network.handshakeTimeoutMs = 5000;
        options.m_network.device[0] = 0x39;
        options.m_network.tls.hostname = "localhost";
        options.m_network.tls.authority = reinterpret_cast<const uint8_t*>(mbedtls_test_ca_crt_rsa_sha256_pem);
        options.m_network.tls.authoritySize = static_cast<uint32_t>(mbedtls_test_ca_crt_rsa_sha256_pem_len);
        options.m_network.tls.handshakeTimeoutMs = 5000;
        options.m_network.tls.entropyContext = &entropyCalls;
        // 只观察随机调用，成功路径仍调用真正的系统强随机源。
        // context 借用原子熵调用计数，bytes 为 size 字节可写输出；计数后返回系统安全随机源的原结果。
        options.m_network.tls.entropy = [](void* context, uint8_t* bytes, uint32_t size) -> int32_t
        {
            static_cast<std::atomic<uint32_t>*>(context)->fetch_add(1);
            return CSystem::secureRandomBytesCallback(nullptr, bytes, size);
        };
        for (uint32_t index = 0; index < 2; ++index)
        {
            requestGrowth[index].store(0);
            submissionGrowth[index].store(0);
            events[index].m_identity = static_cast<uint8_t>(index + 1);
            require(sender.createClient(clients[index]) == NI_OK && sender.prepareGateway(clients[index]) == NI_OK,
                "facade pool create/prepare");
            require(sender.configureDispatch(clients[index], false) == NI_OK, "facade pool post dispatch");
            LockFreeHashMapPoolConfig requests;
            requests.initialCapacity = 0;
            requests.maximumCapacity = index + 2;
            // 观察本实例真实分配，不根据 configure 返回值推断生效。
            // added为新增槽数，未命名字节数不使用；无返回值，原子累计当前实例的requestGrowth。
            requests.m_onGrowth = [&, index](size_t added, uint64_t)
            {
                requestGrowth[index].fetch_add(added);
            };
            NetSenderSubmissionPools pools;
            pools.m_requests.initialCapacity = 0;
            pools.m_requests.maximumCapacity = index + 2;
            // 配置与正文提交都保持独立；回调可能在 NetWork 的内部执行者触发。
            // added 为本次实际新增槽数，第二个未命名字节数不使用；无返回值，累计当前实例的增长量。
            pools.m_requests.m_onGrowth = [&, index](size_t added, uint64_t)
            {
                submissionGrowth[index].fetch_add(added);
            };
            require(sender.configureRequestPool(clients[index], requests) == NI_OK &&
                sender.configureSubmissionPools(clients[index], pools) == NI_OK, "facade pool valid configuration");
        }
        // 两实例都配置后，仅破坏第一实例的候选配置，检出全局覆盖及失败部分提交。
        LockFreeHashMapPoolConfig invalidRequests;
        invalidRequests.initialCapacity = 4;
        invalidRequests.maximumCapacity = 1;
        NetSenderSubmissionPools invalidPools;
        invalidPools.m_requests.initialCapacity = 4;
        invalidPools.m_requests.maximumCapacity = 1;
        require(sender.configureRequestPool(clients[0], invalidRequests) == NI_INVALID_ARGUMENT &&
            sender.configureSubmissionPools(clients[0], invalidPools) == NI_INVALID_ARGUMENT, "facade pool rollback rejection");
        NetSenderGatewayOptions invalid = options;
        invalid.m_network.maxRequests = 0;
        const uint64_t creates = NetSenderFacadePoolHost::m_creates.load();
        const uint64_t connects = NetSenderFacadePoolHost::m_connects.load();
        const uint64_t random = NetSenderFacadePoolHost::m_entropy.load();
        const uint64_t loops = NetSenderFacadePoolHost::m_loops.load();
        require(creates != 0, "facade counted host must be registered by runner");
        NetSenderGatewayOptions invalidLayout = options;
        invalidLayout.m_network.structSize = 0;
        require(sender.connectGateway(clients[0], invalidLayout, &events[0]) == NI_INVALID_ARGUMENT &&
            entropyCalls.load() == 0 && NetSenderFacadePoolHost::m_loops.load() == loops &&
            NetSenderFacadePoolHost::m_creates.load() == creates && NetSenderFacadePoolHost::m_connects.load() == connects &&
            NetSenderFacadePoolHost::m_entropy.load() == random,
            "facade invalid ABI layout must be rejected before execution");
        // HELLO校验会先生成nonce，NetWork也可能先取得执行者；它们不是已接纳连接。
        // 核对公开事务边界：不拨号、不建立代次、不发终态，并可更正同一句柄重试。
        require(sender.connectGateway(clients[0], invalid, &events[0]) == NI_INVALID_ARGUMENT &&
            sender.gatewayGeneration(clients[0]) == 0 && events[0].m_ready.load() == 0 &&
            events[0].m_closed.load() == 0 && !sender.gatewayReady(clients[0]) &&
            NetSenderFacadePoolHost::m_creates.load() == creates && NetSenderFacadePoolHost::m_connects.load() == connects,
            "facade invalid HELLO must not publish connection or generation");
        for (uint32_t index = 0; index < 2; ++index)
        {
            require(sender.connectGateway(clients[index], options, &events[index]) == NI_OK,
                "facade corrected same client connect");
        }
        while (events[0].m_ready.load() != 1 || events[1].m_ready.load() != 1)
        {
            gateway.poll();
            for (uint32_t index = 0; index < 2; ++index)
            {
                require(sender.pollGateway(clients[index]) == NI_READY && !events[index].m_bad.load(),
                    "facade pool actual handshake");
            }
            CSystem::sleepPrecise(1);
        }
        require(NetSenderFacadePoolHost::m_connects.load() > connects && entropyCalls.load() != 0,
            "facade corrected connect must use real host and entropy");
        // 先交错预留且不提交：同时占住 2/3 个槽，上限之外必须拒绝并清零输出。
        for (uint32_t slot = 0; slot < 3; ++slot)
        {
            for (uint32_t index = 0; index < 2; ++index)
            {
                if (slot < index + 2)
                {
                    require(sender.beginRequest(clients[index], 101, 700, 5000, events[index].m_ids[slot]) == NI_OK,
                        "facade configured submission capacity");
                }
            }
        }
        for (uint32_t index = 0; index < 2; ++index)
        {
            uint64_t rejected = 99;
            require(sender.beginRequest(clients[index], 101, 700, 5000, rejected) == NI_LIMIT_EXCEEDED && rejected == 0,
                "facade independent exact submission limit");
            require(submissionGrowth[index].load() == index + 2 && requestGrowth[index].load() == 0,
                "facade actual independent pools before post");
            for (uint32_t slot = 0; slot < index + 2; ++slot)
            {
                const uint8_t body[3] = {static_cast<uint8_t>(index + 1), static_cast<uint8_t>(slot), 0xa7};
                require(sender.postRequest(clients[index], events[index].m_ids[slot], body, sizeof(body)) == NI_OK,
                    "facade pool actual post");
            }
        }
        while (sink.m_messages.size() < 5)
        {
            gateway.poll();
            for (uint32_t index = 0; index < 2; ++index)
            {
                require(sender.pollGateway(clients[index]) == NI_READY && !events[index].m_bad.load(),
                    "facade pool request delivery");
            }
            CSystem::sleepPrecise(1);
        }
        require(sink.m_messages.size() == 5 && requestGrowth[0].load() == 2 && requestGrowth[1].load() == 3,
            "facade request pools physically applied and isolated");
        sink.respond(gateway);
        while (events[0].m_results.load() != 2 || events[1].m_results.load() != 3)
        {
            gateway.poll();
            for (uint32_t index = 0; index < 2; ++index)
            {
                require(sender.pollGateway(clients[index]) == NI_READY && !events[index].m_bad.load(),
                    "facade pool response delivery");
            }
            CSystem::sleepPrecise(1);
        }
        // 第一实例退出后第二实例仍保持同一已就绪代次。
        sender.closeGateway(clients[0]);
        while (sender.pollGateway(clients[0]) == NI_READY)
        {
            gateway.poll();
            require(sender.gatewayReady(clients[1]), "facade other client survives close");
            CSystem::sleepPrecise(1);
        }
        require(sender.destroyClient(clients[0]) == NI_OK && clients[0] == nullptr,
            "facade first client release");
        require(sender.gatewayReady(clients[1]) && !events[0].m_bad.load() && !events[1].m_bad.load(),
            "facade independent lifetime");
        cleanup();
        require(clients[0] == nullptr && clients[1] == nullptr && events[0].m_closed.load() == 1 &&
            events[1].m_closed.load() == 1 && !events[0].m_bad.load() && !events[1].m_bad.load(),
            "facade pool final ownership/terminal counts");
    }
    catch (...)
    {
        cleanup();
        throw;
    }
}