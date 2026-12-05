#pragma once
#include "NetSenderGatewaySnapshot.h"

// 服务端租约正文，固定大端编码；空闲仍保留非回绕序号
struct NetSenderServerLeaseRecord
{
public:
    // 最后一次取得资格的序号，初始0
    uint64_t m_serial;
    // 当前所有者PID，空闲0
    uint32_t m_pid;
    // 当前所有者完整创建身份，空闲0
    uint64_t m_birth;
    // 0空闲、1启动未就绪、2已就绪、3已收到停止请求
    uint32_t m_phase;

public:
    /** 构造从未取得资格的空记录
    */
    NetSenderServerLeaseRecord();
};

// 单执行者上下文，缓存head；共享更新只通过完整不可变正文和CAS提交
class NetSenderServerLeaseContext
{
public:
    /** 初始化本地空状态
    */
    NetSenderServerLeaseContext();

    /** 打开固定整机角色、本次boot的共享页，读取调用者完整身份
    @param [in] create 允许创建协调目录和共享页
    @return NI_OK、NI_NOT_FOUND或错误；不回退用户目录
    */
    int32_t open(bool create);

    /** head 未变使用缓存，否则读取完整快照。
    @param [in] stable true 时重试同次读取内的发布竞争，false 时交给调用方管理期限
    @return 1完整快照、0竞争、-1格式或I/O错误
    */
    int32_t load(bool stable = false);

    /** 一次完整提交；成功才更新本地缓存
    @param [in] record 待提交记录
    @return 1已提交、0竞争、-1错误
    */
    int32_t publish(const NetSenderServerLeaseRecord& record);

    /** 核对本地持有的PID、birth和租约号；fork子进程不能借用
    @return 当前缓存仍是本对象取得的资格
    */
    bool owns() const;

    /** 撤销自身的当前资格，保留首次观察代次及快照，供同一对象在预检后核验。
    @return 释放成功或未持有资格返回true，身份或存储核验失败返回false
    */
    bool relinquish();

    /** 查询完整实例存活性；未知不能当作死亡
    @param [in] pid,birth 要核对的完整实例
    @return 1存活、0确证退出或PID复用、-1未知
    */
    static int32_t alive(uint32_t pid, uint64_t birth);

public:
    // 当前映射所有权，不删除协调文件
    NetSenderGatewaySnapshot m_snapshot;
    // 最新完整缓存
    NetSenderServerLeaseRecord m_record;
    // 当前调用者PID，打开时确定
    uint32_t m_pid;
    // 当前调用者完整创建身份
    uint64_t m_birth;
    // 本对象实际取得的租约序号，0未持有
    uint64_t m_claim;
    // 当前完整缓存对应head
    uint64_t m_head;
    // 本次启动首次完整观察的代次，跨资源预检和acquire重试保持；0也是合法初始值
    uint64_t m_target;
    // 是否已经固定本次启动目标；显式release后新上下文重新观察
    bool m_observed;
    // 是否已读取至少一个完整快照
    bool m_loaded;
};