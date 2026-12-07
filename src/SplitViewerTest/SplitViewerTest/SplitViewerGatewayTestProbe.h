#pragma once
#include "NetInterface/NetInterfaceAPI.h"
#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <vector>

/** 一次真实运输终态的拥有副本；不解析或伪造账户资格
*/
struct SplitViewerGatewayTestReply
{
public:
    // 本次连接代次
    uint64_t m_generation;
    // 原业务请求号
    uint64_t m_request;
    // 实际产品
    uint32_t m_product;
    // 实际消息类型
    uint32_t m_operation;
    // 唯一RPC终态
    uint32_t m_status;
    // 本模块持有的固定测试正文
    std::vector<uint8_t> m_bytes;

public:
    /** 初始化空终态
    */
    SplitViewerGatewayTestReply();
};

/** 有界回调观察器；同时支持SDK内部执行者与测试owner，重复终态视为失败
*/
class SplitViewerGatewayTestProbe
{
public:
    /** 初始化空观察，不访问SDK
    */
    SplitViewerGatewayTestProbe();

    /** 返回context借用本实例的完整正式回调表
    @return v1回调表，实例活到SDK实际释放
    */
    NetInterfaceClientCallbacks callbacks();

    /** 取本号真实终态副本
    @param [in] request 原业务号
    @param [out] reply 成功回填，未到达时保持原值
    @return 本次已到达为true
    */
    bool take(uint64_t request, SplitViewerGatewayTestReply& reply);

    // 回调是否发现重复、非法指针或超预算
    std::atomic<bool> m_bad;
    // 最近ready代次，初始0
    std::atomic<uint64_t> m_generation;
    // 实际关闭通知数量
    std::atomic<uint32_t> m_closed;

private:
    /** 记录真实ready
    @param [in] context 本观察器
    @param [in] generation 代次
    @param [in] requests 协商请求预算
    @param [in] chunk 协商块预算
    */
    static void ready(void* context, uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 有界复制真实终态
    @param [in] context 本观察器
    @param [in] generation 代次
    @param [in] request 原号
    @param [in] product 产品
    @param [in] operation 类型
    @param [in] status 终态
    @param [in] bytes 回调借用字节
    @param [in] size 字节数
    */
    static void result(void* context, uint64_t generation, uint64_t request, uint32_t product,
        uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 本批不请求文件/事件流，未知帧明确标失败
    @param [in] context 本观察器
    @param [in] generation 来源代次
    @param [in] frame 借用帧
    @return 接纳并记录，不重复交付
    */
    static int32_t frame(void* context, uint64_t generation, const NetInterfaceFrame* frame);

    /** 计数真实关闭通知
    @param [in] context 本观察器
    @param [in] generation 来源代次
    @param [in] reason 真实原因
    @param [in] detail 底层详情
    */
    static void closed(void* context, uint64_t generation, int32_t reason, int32_t detail);

private:
    // 只在短锁中复制结果，不调用网络或等待
    std::mutex m_mutex;
    // 每例最多64个终态
    std::map<uint64_t, SplitViewerGatewayTestReply> m_replies;
    // 即使结果已取走仍能检测重复终态
    std::set<uint64_t> m_seen;
};