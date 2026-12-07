#pragma once
#include "PdfReaderResult.h"
#include <atomic>
#include <vector>
#include <memory>




/** 跨线程会话；Core仅执行者访问，唯一PDF执行者写邮箱，GUI消费
*/
class PdfReaderSessionState : public std::enable_shared_from_this<PdfReaderSessionState>
{
public:
    /** GUI中复制配置，不初始化PDF资源
    */
    PdfReaderSessionState();

    /** 只在PDF执行者释放资源；重复调用安全，供最终退出兜底
    */
    void closeCore();

    /** GUI只准备结果及Task，直接提交唯一PDF执行者；失败不占用请求名额
    @param [in] request 已分配身份的请求
    @return true接纳，false未接纳且调用方须回滚等待
    */
    bool dispatch(const PdfReaderRequest& request);

    /** 在唯一执行者操作Core，不访问QWidget
    @param [in] result 当前请求结果
    @param [in] exit 协作取消标志
    */
    void execute(const std::shared_ptr<PdfReaderResult>& result, const std::atomic<bool>& exit);

    /** PDF执行者检查代次后直接发布结果，合并同批GUI通知
    @param [in] result 已完成的请求
    */
    void deliver(const std::shared_ptr<PdfReaderResult>& result);

    /** 工作异常/投递异常的失败出口；仍回报请求身份
    @param [in] result 请求结果
    @param [in] error 异常说明
    */
    void fail(const std::shared_ptr<PdfReaderResult>& result, const char* error);
public:
    // 进程内唯一会话身份，构造后不变
    const uint64_t m_sessionId;
    // GUI递增；PDF执行者只读，隔离过期预览
    std::atomic<uint64_t> m_epoch;
    // GUI关闭即置位，工作中的一次PDFium调用允许自然结束
    std::atomic<bool> m_closing;
    // 执行者完成资源销毁后置位，GUI才能移除最终清理保留引用。
    std::atomic<bool> m_closed;
    // 构造时一次分配，容量覆盖全部预览、业务和关闭；交付不再分配队列节点。
    std::vector<std::shared_ptr<PdfReaderResult>> m_results;
    size_t m_resultHead;
    // 写端与读端分别独占尾、头游标；计数交接槽的所有权。
    size_t m_resultTail;
    std::atomic<size_t> m_resultCount;
    std::atomic<bool> m_detached;
private:
    // GUI创建空桥接；句柄创建、调用与最终释放全部在执行者
    std::unique_ptr<PdfReaderCoreBridge> m_core;
    // GUI启动时的参数快照；任务不读取可变g_config
    const PdfReaderCoreCConfigV2 m_config;
    bool m_initialized;
};