#pragma once
#include "AccountNetworkClient.h"
#include <string>
#include <vector>

// 本用例创建的进程；监视句柄有效期间不混淆复用PID
struct AccountFixtureProcess
{
    /** 初始化未启动的拥有者
    */
    AccountFixtureProcess();

    // Explicit owned process executable.
    std::string m_executable;
    // New exclusive child output file.
    std::string m_log;
    // This child's stop file.
    std::string m_stop;
    // Actual child PID from creation.
    uint32_t m_pid;
    // Owned process monitor prevents PID reuse confusion.
    uint64_t m_monitor;
};

// 隔离实际网关、账号和业务进程；不启动正式单实例，不读正式INI
class AccountNetworkFixture
{
public:
    /** 创建静止夹具
    @param [in] database 本用例随机新库的绝对INI路径
    @param [in] instance 同库多进程的独占目录后缀，只允许英文字母和数字
    */
    explicit AccountNetworkFixture(const std::string& database, const std::string& instance = "");

    /** 正常收敛本用例拥有的进程
    */
    ~AccountNetworkFixture();

    /** 启动明确配置的真实服务并等待实际就绪
    @param [in] products 产品号列表，不允许0或重复
    @param [in] desktop 是否启动隔离桌面客户端网关
    @return 完成就绪且无设施错误
    */
    bool start(const std::vector<uint32_t>& products, bool desktop = false);

    /** 启动并等待一个真实Account客户端
    @param [in] client 调用方拥有的静止客户端
    @param [in] product 已启动公共业务
    @param [in] device 独立设备标识字节
    @param [in] platform 真实宿主的测试设备类别，默认电脑1；分类模拟不作为实机证据
    @return 真实ready
    */
    bool connect(AccountNetworkClient& client, uint32_t product, uint8_t device, uint32_t platform = 1);

    /** 等待本请求唯一结果，期间推进所有有关客户端
    @param [in] clients 本轮有关客户端，不跨线程调用Account
    @param [in] request 目标请求
    @param [in] timeoutMs 观察总期限
    @return 请求实际终态且设施健康
    */
    bool wait(const std::vector<AccountNetworkClient*>& clients, const std::shared_ptr<AccountNetworkRequest>& request,
        uint32_t timeoutMs = 12000);

    /** 非阻塞检查所有拥有进程仍存活
    @return 全部存活，否则保留首个错误
    */
    bool healthy();

    /** 顺序请求本用例所有进程正常退出并检查结果
    @return 全部退出0且监视句柄释放
    */
    bool stop();

    /** 受控停止并重建独立账号进程，保留同一随机库
    @return 新进程真实ready
    */
    bool restartAccount();

    /** 读取账号进程实际资源
    @param [out] privateBytes 私有字节
    @param [out] workingSet 工作集字节
    @param [out] cpuTime100ns CPU时间
    @param [out] handles 句柄数
    @param [out] threads 线程数
    @return 实际采样成功
    */
    bool resources(uint64_t& privateBytes, uint64_t& workingSet, uint64_t& cpuTime100ns,
        uint32_t& handles, uint32_t& threads);

    /** 当前用例绝对输出目录
    @return 属于本用例的日志和指标根
    */
    const std::string& directory() const;

    /** 首个实际错误
    @return 无秘密诊断
    */
    const std::string& error() const;

    /** 独占写入文本，不覆盖已有文件
    @param [in] path 绝对路径
    @param [in] text 内容
    @return 完整写入并关闭成功
    */
    static bool write(const std::string& path, const std::string& text);

private:
    /** 在测试owner启动子进程或连接之前绑定该组独立网关角色
    @return 作用域有效且控制目录准备成功
    */
    bool activateScope();
    // 同一测试可同时运行多个网关组；每组拥有唯一角色作用域。
    std::string m_scope;

private:
    /** 验证独立夹具标记，短命自检子进程必须回收
    @param [in] executable 待验证程序
    @param [in] role 预期Server/Account/Product/Test角色
    @return 自检成功
    */
    bool verify(const std::string& executable, const std::string& role);

private:
    /** 启动实际进程并等待本进程日志中的就绪记录
    @param [in] executable 明确绝对路径
    @param [in] arguments 原始参数
    @param [in] name 本夹具内唯一名字
    @param [in] ready 就绪标识
    @param [out] index 进程登记下标
    @return 创建和就绪成功
    */
    bool launch(const std::string& executable, const std::vector<std::string>& arguments,
        const std::string& name, const std::string& ready, size_t& index);

    /** 对拥有的单进程写停止文件并等待实际退出
    @param [in] process 本夹具进程
    @return 实际退出0
    */
    bool stopOne(AccountFixtureProcess& process);

    /** 把服务输入和明确错误写入owner诊断
    @param [in] message 无秘密原因
    */
    void fail(const std::string& message);

private:
    // Random isolated database INI.
    std::string m_database;
    // This case's exclusive output root.
    std::string m_directory;
    // First observable failure.
    std::string m_error;
    // Owned children in creation order.
    std::vector<AccountFixtureProcess> m_processes;
    // Actual ready loopback gateway port.
    uint32_t m_port;
    // Owned server gateway PID.
    uint32_t m_gatewayPid;
    // Optional owned desktop gateway PID.
    uint32_t m_clientPid;
    // Current AccountServer child index.
    size_t m_accountIndex;
    // Unique restart log suffix.
    uint32_t m_accountRestarts;
};