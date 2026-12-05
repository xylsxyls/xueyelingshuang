#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "NetInterface/NetInterfaceAPI.h"
#include "../../NetPeer/NetPeer/src/NetHostSocket.h"
#define NET_DIRECTORY_INTERVAL_PRIVATE
#include "NetGatewayDirectoryStoreTest.h"
#undef NET_DIRECTORY_INTERVAL_PRIVATE
#define NetGatewayDirectoryStore NetIntervalDirectoryStore
#define NetGatewayDirectoryStoreState NetIntervalDirectoryState
#include "../../NetPeer/NetPeer/src/NetGatewayDirectoryStoreState.h"
#undef NetGatewayDirectoryStoreState
#undef NetGatewayDirectoryStore
// 单个私有翻译单元时钟，不修改共享 SDK 时间。
class NetDirectoryIntervalClock : public NetInterface
{
public:
    /** 读取本场景的受控单调时间
    @return 当前单调毫秒，零也是合法起点
    */
    static uint64_t monotonicMilliseconds();
public:
    // 零也是合法时刻。
    static uint64_t m_now;
};
// 本场景拥有的熵状态，回调只借用它，不用于安全凭据
struct NetDirectoryIntervalEntropy
{
public:
    // 实际随机源调用次数。
    uint32_t m_calls;
    // 是否返回熵错误，触发保留待写快照的重试。
    bool m_fail;

public:
    /** 创建仅用于临时测试文件名的熵回调状态
    @param [in] fail 是否报告随机源失败
    */
    explicit NetDirectoryIntervalEntropy(bool fail);

    /** 填充确定性测试字节并记录实际调用次数
    @param [in] context 非空，指向寿命覆盖回调的本场景熵对象
    @param [out] output 容量至少 size 字节的有效输出区
    @param [in] size 输出字节数
    @return 正常模式返回 0，失败模式返回 -1
    */
    static int32_t fill(void* context, uint8_t* output, uint32_t size);
};
#endif