#pragma once
#include "SplitViewerCore/SplitViewerCoreAPI.h"
#include <QString>
#include <mutex>
#include <vector>

/** 测试进程级有界耗时记录；生命周期覆盖失败后仍在收尾的账户Task，不接收正文或凭据。 */
class SplitViewerAccountLatency
{
public:
    /** 取得测试进程唯一统计对象，不能并发运行两批账户集成用例
    @return 进程内对象引用
    */
    static SplitViewerAccountLatency& instance();
    /** 清空上一批并绑定本批配置；只有测试用例使用，不影响产品默认配置
    @param [in,out] config 将在启动Task前复制的配置
    */
    void begin(SplitViewerCoreAccountConfig& config);
    /** 写逐请求明细和按接口汇总；没有测到的接口明确NOT_RUN
    @param [in] directory 本项独占报告目录
    @param [in] complete 所属账户Task已经收尾
    @return 文件写入成功且本产品11个账号接口均有唯一终态样本
    */
    bool write(const QString& directory, bool complete);

private:
    /** 一条不包含用户信息的本地测量，不是网络协议DTO。 */
    struct Record
    {
        // 真实连接代次和完整原请求号
        uint64_t m_generation;
        uint64_t m_request;
        // 公开Account命令及分别记录的传输/账号结果
        uint32_t m_operation;
        uint32_t m_transport;
        int32_t m_result;
        // 从提交开始至业务owner结算终态的耗时，毫秒
        uint64_t m_elapsedMs;
    };
    /** 初始化为空；不创建文件或工作线程。 */
    SplitViewerAccountLatency();
    /** Core唯一业务owner回调，有界记录后立即返回
    @param [in] context 本进程唯一统计对象
    @param [in] generation 原连接代次
    @param [in] request 原预留号，0为尚未预留的失败
    @param [in] operation Account命令
    @param [in] transport 传输或本地终态
    @param [in] result Account结果
    @param [in] elapsedMs 提交到业务结算的单调耗时
    */
    static void finished(void* context, uint64_t generation, uint64_t request, uint32_t operation,
        uint32_t transport, int32_t result, uint64_t elapsedMs);
    // 锁内仅访问有界记录，不做文件IO
    std::mutex m_mutex;
    // 上限由测试Config给出；溢出明确失败，不无限积累
    std::vector<Record> m_records;
    // 回调分配失败或超预算时置位
    bool m_failed;
};