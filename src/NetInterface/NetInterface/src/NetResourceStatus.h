#pragma once
#include "NetInterfaceTypes.h"
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"

// 网络组件共用的底层队列与索引结果转换。
class NetInterfaceAPI NetResourceStatus
{
public:
    /** 将底层队列的配置、初始化或提交结果转换为网络接口的返回码
    @param [in] result 本次队列操作的结果
    @return 参数、容量、内存、原子能力及状态分别报告
    */
    static int32_t queue(LockFreeQueueResult result);

    /** 将底层索引状态转换为网络接口的返回码；写操作须先检查其 m_committed
    @param [in] status 索引初始化、查询、遍历或未提交操作的状态
    @return 保护记录或目录容量耗尽返回 NI_LIMIT_EXCEEDED，缺少原子能力返回 NI_NOT_SUPPORTED
    */
    static int32_t index(LockFreeHashMapStatus status);
};