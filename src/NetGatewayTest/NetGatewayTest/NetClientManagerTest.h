#pragma once
#include <string>
#include <vector>
#include <csignal>

class NetClientManager;

// 每次信号场景独占保存原处理器，任何测试失败出口都先回收Manager再恢复信号。
class NetManagerTestSignalScope
{
public:
    /** 保存当前SIGINT并设为忽略，供Manager安装及恢复场景使用
    @param [in,out] manager 当前测试进程内的管理器，作用域退出时保证uninit
    */
    explicit NetManagerTestSignalScope(NetClientManager& manager);

    /** 回收当前管理器并恢复进入本作用域前的信号处理器
    */
    ~NetManagerTestSignalScope();

    /** 查询原处理器是否成功保存
    @return 保存成功时true
    */
    bool valid() const;

private:
    NetClientManager& m_manager; // 借用的当前管理器，生命周期覆盖本作用域
    void (*m_previous)(int); // 原SIGINT处理器；SIG_ERR表示安装失败
};

// 在独立子进程核对管理单例、任务停止、信号恢复及分配失败回收。
class NetClientManagerTest
{
public:
    /** 创建隔离子进程并等待完整验证
    */
    static void run();

    /** 在未配置宿主的新进程中运行真实管理类
    @param [in] root 当前测试进程独占的输出目录
    @return 0通过，非0失败
    */
    static int check(const std::string& root);

    /** 在已真实授权的独立Manager子代执行生命周期组
    @param [in] arguments 测试分组、门文件及完整生产启动参数，不含程序名
    @return 全部断言通过且收尾完成时0
    */
    static int child(const std::vector<std::string>& arguments);

    /** 作为NetGatewayTestClient测试宿主运行实际客户端管理类
    @param [in] argc 原始参数数量
    @param [in] argv 原始参数，Windows由系统读取UTF8参数
    @return 管理进程退出码
    */
    static int host(int argc, char** argv);
};