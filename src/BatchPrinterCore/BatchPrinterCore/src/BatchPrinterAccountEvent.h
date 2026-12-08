#pragma once
#include <stdint.h>
#include <vector>

/** 回调借用数据的有界副本；生产者交入队列后由账号执行者处理，析构擦除可能包含token的响应
*/
struct BatchPrinterAccountEvent
{
public:
    // 回调事件种类，用于在poll之外区分就绪、结果、断线和会话事件
    uint32_t m_kind;
    // 生成本回调的网络连接代次，迟到旧代不得恢复身份
    uint64_t m_generation;
    // 本轮唯一请求编号，0表示没有在途请求
    uint64_t m_request;
    // Account既有命令编号，0表示当前没有待执行命令
    uint32_t m_operation;
    // RPC状态码，用于区分传输失败与Account正文中的业务结果
    uint32_t m_status;
    // 拥有的编码正文副本，跨回调存活，释放前擦除敏感字节
    std::vector<uint8_t> m_body;

public:
    /** 初始化回调副本元信息，不持有借用正文
    */
    BatchPrinterAccountEvent();

    /** 擦除拥有的响应正文，避免令牌残留
    */
    ~BatchPrinterAccountEvent();

    /** 交换拥有的消息正文，不复制或分配；原有敏感数据仍由持有者析构擦除
    @param [in,out] other 另一条拥有型事件
    */
    void swap(BatchPrinterAccountEvent& other);
};