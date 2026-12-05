#ifndef NET_SENDER_SERVER_LEASE_H
#define NET_SENDER_SERVER_LEASE_H
#include "NetSenderMacro.h"
#include <stdint.h>

// 服务端网关的单实例资格；每个对象仅由一个生命周期执行者串行使用
// 使用本机本次boot的共享原子快照，正文和进程身份检查仅用于启动、发现与收尾
class NetSenderAPI NetSenderServerLease
{
public:
    /** 构造尚未打开的租约，不申请资源
    */
    NetSenderServerLease();

    /** 兜底释放本对象资格和映射；正常关闭必须先等待任务完成并显式release
    */
    ~NetSenderServerLease();

    /** 申请当前服务端资格；替换只针对本对象首次完整观察的旧代，不追逐竞争者的新代
    先acquire(false)观察、完成资源预检再acquire(true)时仍固定同一目标；重复失败也不切换目标。
    要开始独立的新启动请求，须先release清除本对象的观察状态。
    @param [in] replace false遇到活持有者立即返回0；true先发布旧代停止，再等待释放或确证死亡
    @param [in] timeoutMs 同一单调总期限，0至30000毫秒；0允许一次立即尝试和一次停止提交
    @return 1取得、0已有持有者或竞争/期限失败、负数错误；取得后须release
    */
    int32_t acquire(bool replace, uint32_t timeoutMs);

    /** 申请资格并区分真实存活的既有实例与单纯竞争/超时。
    @param [in] replace,timeoutMs 与两参数acquire相同
    @param [out] existing 普通常驻申请确证另一完整身份仍持有时true，其余false
    @return 与两参数acquire相同；仅existing为true时可对业务报告复用
    */
    int32_t acquire(bool replace, uint32_t timeoutMs, bool& existing);

    /** 发布或撤销本代就绪；STOPPING阶段拒绝重新就绪
    @param [in] ready true表示实际监听已经完成；false只撤销可发现性
    @return 同一PID、birth和租约号的更新成功时true
    */
    bool setReady(bool ready);

    /** 读取本代停止意图，未变head只读共享原子字
    @param [out] requested 成功写当前停止意图，失败保持
    @return 本对象仍持有同一完整资格且读取成功时true
    */
    bool stopRequested(bool& requested);

    /** 任务、线程、接收器全部收敛后归还本代资格；宿主进程可以继续存活
    @return 成功或本对象未取得资格为true；失败保留本地资格供重试，不清除新代
    */
    bool release();

    /** 查询本地资格与映射是否已全部归还，不访问共享文件
    @return 未打开或已成功release时true
    */
    bool isClosed() const;

    /** 查询本机唯一已就绪的服务端，错误时不创建协调文件或回退目录
    @param [in] specified 0自动发现，正数限定PID，负数非法
    @param [out] pid 成功为实际PID，其余清零；仍须完成实际TLS认证
    @return NI_OK、NI_NOT_FOUND或读取/格式/身份查询错误
    */
    static int32_t findReady(int32_t specified, int32_t& pid);

private:
    /** 禁止复制资格
    @param [in] other 原对象
    */
    NetSenderServerLease(const NetSenderServerLease& other);

    /** 禁止赋值资格
    @param [in] other 原对象
    @return 不提供实现
    */
    NetSenderServerLease& operator=(const NetSenderServerLease& other);

private:
    // 同模块分配与释放的私有上下文，空表示未打开
    void* m_context;
};
#endif