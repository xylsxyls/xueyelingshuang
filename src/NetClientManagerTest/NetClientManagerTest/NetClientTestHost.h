#pragma once
#include "../../NetClientManager/NetClientManager/NetClientGateway.h"
#include "CSystem/CSystemAPI.h"
#include <string>
#include <vector>

// 测试宿主只观察真实Supervisor授权和Manager生命周期，控制目录由父用例隔离。
class ClientTestSystem : public CSystem
{
public:
    /** 从实际平台命令行移除测试分派选项，检查回环网关不涉及部署路径和守护
    @param [in] argc,argv 原始参数
    @param [out] options 交给管理器的参数，每项保持原顺序
    @return 模式和回环约束都满足时为 true
    */
    static bool commandArguments(int32_t argc, char** argv, std::vector<std::string>& options);

    /** 转交实际系统睡眠，短时运行用例观察公布就绪后申请的等待
    @param [in] milliseconds 毫秒数
    */
    static void Sleep(long long milliseconds);

    /** 转交真实输出；只记录已实际发布的STARTED及完成收尾的STOPPED
    @param [in] text,stream 生产文本与目标流，调用期间借用
    @param [in] writer,flusher 调用方CRT的实际写入和刷新函数
    @return 真实CSystem输出结果，观察不改变成功或失败
    */
    static bool writeTextOutput(const char* text, FILE* stream,
        int (*writer)(const char*, FILE*) = &::fputs, int (*flusher)(FILE*) = &::fflush);

#ifdef _WIN32
    /** 核对原工作目录中的 CLI 和异常退出后 Guard 实际转交的参数；全部输入均由本子进程独占创建
    @return 两种协议均保留原目录、参数顺序和值且清理成功时返回 0
    */
    static int guardPathReplay();

#endif
};

/** 按测试主程序选择的模式启动独立网关或 Windows 守护宿主
@param [in] argc,argv 原始平台参数；宿主只接受测试专用模式及允许的回环参数
@param [in] guard true 运行守护参数处理与监视，false 运行网关
@return 管理逻辑的退出码，非法用法返回 2
*/
int RunNetClientTestHost(int argc, char** argv, bool guard);

/** 检查协议 2 的六种记录池各自使用配置容量、小正文独立限流以及无上限增长
@return 真实分配、满池拒绝与归还复用均符合配置时返回 0
*/
int TestClientSessionPools();
// 按池类型保存当前测试登记的真实生产成员，不改变生产类访问属性。
template<class Pool> struct ClientPoolAccess
{
    // 唯一池类型对应的生产成员指针。
    typedef Pool NetClientGateway::*Type;
    // 显式实例化后非空；本用例只读此指针。
    static Type m_member;
};

// 显式实例化期间将 private 成员地址登记到该类型的观察槽。
template<class Pool, Pool NetClientGateway::*Member> struct ClientTestPoolMember
{
    // 保存本次静态登记结果，保证每个池仍观察真实生产对象。
    static const typename ClientPoolAccess<Pool>::Type m_value;
};

/** 将配置对应的真实对象池填满，归还一个槽后再次借用
@param [in,out] pool 网关拥有的对象池
@param [in] count,args 实际物理上限与构造参数
@return 只在超额分配被拒且归还能复用时返回 true
*/
template<class T, class... Args>
static bool ClientCheckPool(NetObjectPool<T>& pool, size_t count, const Args&... args);

#include "NetClientTestHost.inl"
/** 将父测试通过真实Supervisor生成的完整授权身份附加到业务配置
@param [in] configuration 当前场景的业务参数
@return 生产Manager实际解析的完整参数；没有父测试身份时抛普通测试异常
*/
std::vector<std::string> ClientTestManagerArguments(const std::vector<std::string>& configuration);
/** 在真实Guard已生成许可的子进程复用桥接资源配置场景
@param [in] arguments Guard实际传给Manager的完整参数
@return 真实Manager生命周期及原桥接配置计数均满足时0
*/
int RunNetClientBridgeHost(const std::vector<std::string>& arguments);