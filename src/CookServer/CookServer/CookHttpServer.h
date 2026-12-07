#pragma once
#include "CookVideoHttpNetworkTask.h"
#include "CookMediaLease.h"
#include <memory>
#include <string>
#include <vector>

/** 独立媒体进程宿主，拥有父进程句柄、HTTP运行时及语音接收器 */
class CookHttpServer
{
public:
    /** 只初始化安全状态，不启动线程或监听 */
    CookHttpServer();

    /** 收敛本进程HTTP、语音任务及父进程句柄 */
    ~CookHttpServer();

    /** 只接受CookServer提供的私有启动参数，不初始化数据库或网关
    @param [in] arguments 通道标志、独占目录、父PID及资源根
    @return 正常停止为0，参数或实际启动失败为非0
    */
    int32_t run(const std::vector<std::string>& arguments);

    /** 正常停止或部分初始化失败均可重复调用 */
    void stop();

private:
    /** 禁止复制运行时所有权
    @param [in] other 另一宿主
    */
    CookHttpServer(const CookHttpServer& other);

    /** 禁止赋值运行时所有权
    @param [in] other 另一宿主
    @return 不提供实现
    */
    CookHttpServer& operator=(const CookHttpServer& other);

private:
    // 仅宿主创建、等待和释放，Windows外为空
    void* m_owner;
    // 只回收本进程创建的ProcessWork接收器
    bool m_ownsVoiceReceive;
    // 网络和磁盘任务实际完成后才销毁
    // 核验器比所有HTTP工作活得更久
    std::unique_ptr<CookMediaLease> m_authority;
    CookVideoHttpRuntime m_runtime;
};