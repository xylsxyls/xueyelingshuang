#pragma once
#include "NetInterface/NetInterfaceAPI.h"
#include <atomic>
#include <vector>

// 两轮真实收发各有四个独立生产者，单个编号槽只发布一次，任务收敛后统计耗时。
struct NetTestSubmissionLog
{
    // 每轮使用四个独立任务，每个任务实际提交八条请求。
    static const unsigned Producers = 4;
    static const unsigned PerProducer = 8;
    static const unsigned Sent = Producers * PerProducer;
    // 另外六条只登记后关闭，两次连接均需验证全部终态。
    static const unsigned Pending = 6;
    static const unsigned PerRound = Sent + Pending;
    static const unsigned Rounds = 2;
    // 生产者或主执行者在发包／请求关闭前发布真实编号，零表示未开始。
    std::atomic<uint64_t> m_ids[Rounds][PerRound];
    // 各生产者独占本轮的八个位置；异步投递不记录同步调用耗时。
    uint32_t m_micros[Rounds][Sent];

    /** 清空编号并将所有未采样位置设为 UINT32_MAX。 */
    NetTestSubmissionLog();

    /** 核对本代实际请求与完整正文；关闭时仅允许未提交的六条请求收到取消。
    @param [in] generation,id 会话代次及真实回调编号
    @param [in] status,bytes,size 终态与回调内借用的正文
    @return 状态、编号和完整预期正文均匹配时为 true
    */
    bool matches(uint64_t generation, uint64_t id, uint32_t status, const uint8_t* bytes, uint32_t size) const;

    /** 在生产者退出后收集实际同步样本，升序供调用者取分位数。
    @return 微秒样本；只使用异步投递时为空
    */
    std::vector<uint32_t> sortedMicros() const;
};