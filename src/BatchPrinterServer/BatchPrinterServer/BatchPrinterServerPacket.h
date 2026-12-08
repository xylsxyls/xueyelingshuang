#pragma once
#include "NetSender/NetSenderAPI.h"
#include <vector>

/** 业务任务交回网络执行者后的处理方式，不改变网关协议
*/
enum BatchPrinterServerDisposition
{
    // 通过任务校验，交既有NetSender转发器处理
    BatchPrinterServerForward,
    // 以RPC错误异步回复，不执行业务副作用
    BatchPrinterServerReject,
    // 旧代、取消或过期结果只释放预算
    BatchPrinterServerDrop,
    // 服务就绪通知，只在回调外输出状态
    BatchPrinterServerReady,
    // 服务关闭通知，由网络执行者完成收敛
    BatchPrinterServerClosed
};

/** 网络借用帧的独占副本，跨线程只转移shared_ptr；正文释放前擦除
*/
struct BatchPrinterServerPacket
{
    /** 初始化独占帧副本及代次、预算归属
    */
    BatchPrinterServerPacket();
    /** 擦除拥有的敏感正文，不访问网络对象
    */
    ~BatchPrinterServerPacket();
    /** 构造当前拥有正文的借用帧，仅供调用期间使用
    */
    NetInterfaceFrame view() const;
    // 不持有正文指针的帧元信息；临时view再绑定拥有的正文
    NetInterfaceFrame m_frame;
    // 网关提供的可信来源副本，不从客户端正文恢复身份
    NetInterfaceOrigin m_origin;
    // 本任务拥有的帧正文，原回调缓冲失效后仍可使用
    std::vector<uint8_t> m_bytes;
    // 服务连接代次，断代后旧任务和旧结果只能丢弃
    uint64_t m_epoch;
    // 回调接纳时的单调毫秒时刻，用于把排队耗时计入总期限
    uint64_t m_receivedAt;
    // 请求原始截止时刻，单调毫秒；0表示通知不适用请求期限
    uint64_t m_deadline;
    // 承担该请求的worker下标，用于归还其负载及全局预算
    uint32_t m_worker;
    // 接纳时分配的兜底槽下标，UINT32_MAX表示尚未预留；归还预算前保持不变。
    uint32_t m_completionSlot;
    // RPC状态码，用于区分传输失败与Account正文中的业务结果
    uint32_t m_status;
    // 任务处理后的转发、拒绝、丢弃或生命周期通知类型
    BatchPrinterServerDisposition m_disposition;
};