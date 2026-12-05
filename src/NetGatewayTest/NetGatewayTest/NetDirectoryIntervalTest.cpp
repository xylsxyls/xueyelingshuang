#include "NetDirectoryIntervalTest.h"
#include "NetDirectoryIntervalFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include <cstdio>
#include <cstring>
uint64_t NetDirectoryIntervalClock::m_now = 0;
uint64_t NetDirectoryIntervalClock::monotonicMilliseconds() { return m_now; }
NetDirectoryIntervalEntropy::NetDirectoryIntervalEntropy(bool fail) : m_calls(0), m_fail(fail) {}
int32_t NetDirectoryIntervalEntropy::fill(void* context, uint8_t* output, uint32_t size)
{
    NetDirectoryIntervalEntropy& entropy = *static_cast<NetDirectoryIntervalEntropy*>(context);
    ++entropy.m_calls;
    std::memset(output, 0x51, size);
    return entropy.m_fail ? -1 : 0;
}
#define NetGatewayDirectoryStore NetIntervalDirectoryStore
#define NetGatewayDirectoryStoreState NetIntervalDirectoryState
#define NetInterface NetDirectoryIntervalClock
#include "../../NetPeer/NetPeer/src/NetGatewayDirectoryStore.cpp"
#include "../../NetPeer/NetPeer/src/NetGatewayDirectoryStoreState.cpp"
#undef NetInterface
#undef NetGatewayDirectoryStoreState
#undef NetGatewayDirectoryStore

/** 公开open/queue/poll驱动真实状态，文件完成由已隔离的后端提供。
@param [in] origin 单调时刻0或1000
@param [in] fail 熵是否失败；失败仍须遵守写合并间隔
@return 到期前不重试、到期时重试，重开不继承上次限制
*/
static bool DirectoryIntervalScenario(uint64_t origin, bool fail)
{
    NetIntervalDirectoryStore store(100);
    NetDirectoryIntervalEntropy entropy(fail);
    NetInterfaceDirectoryPoint node;
    node.m_name = "node.0123456789abcdef0123456789abcdef";
    node.m_address = "127.0.0.1"; node.m_port = 23456; node.m_capacity = 32; node.m_boot = 9;
    std::vector<NetInterfaceDirectoryPoint> points(1, node);
    bool passed = true;
    for (uint32_t round = 0; round < 2; ++round)
    {
        NetDirectoryIntervalClock::m_now = origin;
        passed = store.open("controlled.interval.cache", NetDirectoryIntervalEntropy::fill, &entropy) == NI_OK && passed;
        NetDirectoryStoreTestBackend* backend = static_cast<NetDirectoryStoreTestBackend*>(NetFileIoTestBackend::m_current);
        store.poll(); backend->finish(NI_NOT_FOUND, 0, 0); store.poll();
        const uint32_t before = entropy.m_calls;
        passed = store.queue(points) == NI_OK && passed;
        store.poll();
        passed = entropy.m_calls == before + 1 && passed;
        if (!fail)
        {
            passed = backend->m_job.operation == NET_FILE_IO_OPEN_TEMPORARY && passed;
            backend->finish(NI_OK, 41, 0); store.poll();
            passed = backend->m_job.operation == NET_FILE_IO_WRITE && passed;
            backend->finish(NI_OK, 41, backend->m_copy.size()); store.poll();
            passed = backend->m_job.operation == NET_FILE_IO_PUBLISH && passed;
            backend->finish(NI_OK, 41, 0); store.poll();
            passed = store.queue(points) == NI_OK && passed;
        }
        for (uint32_t at = 1; at <= 99; at += 98)
        {
            NetDirectoryIntervalClock::m_now = origin + at;
            store.poll();
            passed = entropy.m_calls == before + 1 && passed;
        }
        NetDirectoryIntervalClock::m_now = origin + 100;
        store.poll();
        passed = entropy.m_calls == before + 2 && passed;
        store.shutdown(); backend->m_done = true; store.poll();
        passed = store.stopped() && passed;
    }
    std::printf("DIRECTORY_INTERVAL origin=%llu entropyFailure=%u %s\n",
        static_cast<unsigned long long>(origin), fail ? 1U : 0U, passed ? "PASS" : "FAIL");
    return passed;
}
bool NetDirectoryIntervalTest::run()
{
    bool passed = true;
    for (uint32_t origin = 0; origin < 2; ++origin)
        for (uint32_t fail = 0; fail < 2; ++fail)
            passed = DirectoryIntervalScenario(origin * 1000, fail != 0) && passed;
    return passed;
}
#endif