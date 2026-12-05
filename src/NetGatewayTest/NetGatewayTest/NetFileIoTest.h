#pragma once
#if defined(NET_DIRECTORY_INTERVAL_PRIVATE)
#include "../../NetPeer/NetPeer/src/NetFileIo.h"
#else
#include "NetPeer/NetFileIo.h"
#endif

// 无线程/磁盘的门面契约观察器，验证转交、异常和所有权
class NetFileIoTestBackend : public NetFileIoBackend
{
public:
    /** 初始化未停止后端，并记录本轮对象
    */
    NetFileIoTestBackend();

    /** 记录实际析构
    */
    virtual ~NetFileIoTestBackend();

    /** 不创建资源；模式6抛异常，模式19回入门面stop
    @return 默认OK，模式5返回INVALID_ARGUMENT并标记完成
    */
    virtual int32_t init();

    /** 分配本后端递增号；m_throw开启时抛异常
    @param [out] id 先写递增号；模式7故意写0以检查外层拒绝
    @return 默认OK，模式4返回LIMIT_EXCEEDED
    */
    virtual int32_t nextRequestId(uint64_t& id);

    /** 记录转交；模式8抛异常，模式18/21检查门面重入拒绝
    @param [in] request 借用请求，重入场景使用其编号及完整副本，不执行文件I/O
    @return 默认OK，模式9故意返回READY，重入隔离不符返回PROTOCOL_ERROR
    */
    virtual int32_t submit(const NetFileIoRequest& request);

    /** 记录取消入口；模式10抛异常
    @param [in] id 未使用
    @return NOT_FOUND
    */
    virtual int32_t cancel(uint64_t id);

    /** 模拟无结果、异常及畸形完成记录，验证外层输出清理和契约校验
    @param [out] result 先清零；模式4及m_throw故意污染，模式11至15填入无效字段
    @return 模式11至15返回READY，其余无异常时返回NEED_MORE；m_throw开启时抛异常
    */
    virtual int32_t peek(NetFileIoResult& result);

    /** 无可消费结果；模式16抛异常
    @param [in] id 未使用
    @return INVALID_STATE
    */
    virtual int32_t consume(uint64_t id);

    /** 先记录停止，不假设工作立即完成；模式3随后抛异常
    */
    virtual void stop();

    /** 查询由用例设置的完成标志；模式17抛异常
    @return 是否完成
    */
    virtual bool done() const;

    /** 无实际资源需要释放；模式20模拟uninit异常
    */
    virtual void uninit();

    /** 返回指定模式的后端，测试工厂异常/空返回
    @return 模式0新后端、1空、2抛异常
    */
    static NetFileIoBackend* create();

public:
    // 工厂模式，仅测试单执行者使用
    static uint32_t m_mode;
    // 最新创建实例，完成/销毁前有效
    static NetFileIoTestBackend* m_current;
    // 回入停止/释放测试的门面，不由后端拥有。
    static NetFileIo* m_owner;
    // 实际析构计数
    static uint32_t m_destroyed;
    // 后端本地递增号
    uint64_t m_next;
    // 被转交的请求数
    uint32_t m_submitted;
    // 控制next/peek异常
    bool m_throw;
    // stop是否到达
    bool m_stopped;
    // 工作是否完成，stop不替代此状态
    bool m_done;
};