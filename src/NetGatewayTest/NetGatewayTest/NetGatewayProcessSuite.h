#pragma once
#include "NetTestProcess.h"
#include "NetSender/NetSenderGatewaySupervisor.h"
#include <memory>
#include <string>
#include <vector>

// 真实进程链路的C++夹具；保存每一个自建进程，不借用或终止现存业务进程
class NetGatewayProcessSuite
{
public:
    /** 初始化本批次目录与候选程序位置，目录须由入口独占创建
    @param [in] binaries 配套候选EXE/DLL目录
    @param [in] output 空的本次测试目录
    */
    NetGatewayProcessSuite(const std::string& binaries, const std::string& output);

    /** 先通知所有自有常驻进程停止，再回收剩余自有句柄
    */
    ~NetGatewayProcessSuite();

    /** 调用指定真实进程场景，所有失败均返回非零
    @param [in] argc 完整命令行项数
    @param [in] argv --process-fixture选择parser/replacement/singleton/background/luma，另含--bin和--output
    @return 0全部通过，1用例失败，2参数或平台不支持，3报告写入失败
    */
    static int run(int argc, char** argv);

    /** 验证根进程已退出但后代驻留时不能通过，并在析构后确认自有后代已回收
    @param [in] executable 当前测试EXE完整路径
    @param [in] output 本次独占目录
    @return 拒绝遗留且最终没有自有进程残留时true；仅Windows运行
    */
    static bool finalizationProbe(const std::string& executable, const std::string& output);

private:
    /** 通知驻留进程退出并在一个固定期限内核对每个自有作业树
    @param [in] timeoutMs 总等待毫秒，0仅查询
    @return 全部树已收敛才true；失败不会因之后强制清理变为通过
    */
    bool finish(uint32_t timeoutMs);

    /** 禁止复制运行进程的所有权
    @param [in] other 原对象
    */
    NetGatewayProcessSuite(const NetGatewayProcessSuite& other);

    /** 禁止赋值运行进程的所有权
    @param [in] other 原对象
    @return 不提供实现
    */
    NetGatewayProcessSuite& operator=(const NetGatewayProcessSuite& other);

    /** 核对三个候选程序均为隔离夹具入口，避免把普通部署程序当测试宿主
    */
    void verifyHosts();

    /** 启动一个候选进程并登记终止所有权
    @param [in] name 本用例日志和停止文件的唯一名称
    @param [in] filename 候选目录内EXE名称
    @param [in] arguments 除驻留参数外的原始参数
    @param [in] resident 是否自动添加本用例停止文件和90秒兜底期限
    @param [in] normalStartup Windows正常启动，不由夹具隐藏被测GUI
    @return 本夹具借用的子进程；失败抛出测试异常
    */
    NetTestProcess& launch(const std::string& name, const std::string& filename,
        const std::vector<std::string>& arguments, bool resident, bool normalStartup = false);

    /** 从本次部署目录启动程序并登记作业所有权
    @param [in] name 本次唯一日志名称
    @param [in] executable 完整候选路径
    @param [in] arguments 原始参数
    @param [in] normalStartup Windows不强制隐藏程序
    @return 夹具拥有的子进程；失败抛出测试异常
    */
    NetTestProcess& launchPath(const std::string& name, const std::string& executable,
        const std::vector<std::string>& arguments, bool normalStartup = false);

    /** 对已确认退出的子进程读取最终完整日志行
    @param [in,out] process 已由 exited 或 wait 检查结束的进程
    @param [in] prefix 必须出现的行首前缀
    @return 匹配行，缺失时抛出测试异常
    */
    std::string finalLine(NetTestProcess& process, const std::string& prefix);

    /** 等待完整日志行，同时检查本次进程身份和生存状态
    @param [in,out] process 本夹具拥有的目标进程
    @param [in] prefix 日志行前缀，必须从行首开始
    @param [in] timeoutMs 总期限，包含进程提前退出判断
    @param [in] allowCompleted 是否接受已正常退出的有限任务留下的完整记录，常驻就绪标记要求进程仍在运行
    @return 匹配的完整行；失败抛出测试异常
    */
    std::string waitLine(NetTestProcess& process, const std::string& prefix, uint32_t timeoutMs, bool allowCompleted = false);

    /** 从完整日志行读取一个无溢出十进制字段，不接受只匹配数字前缀
    @param [in] line 完整日志行
    @param [in] key 包含等号的字段名
    @return 正数；不存在、零、重复或非十进制时抛出测试异常
    */
    static uint32_t number(const std::string& line, const std::string& key);

    /** 要求该进程按期正常退出，非零、超时和崩溃均为失败
    @param [in,out] process 本夹具拥有的目标进程
    @param [in] timeoutMs 最长等待毫秒
    */
    static void exited(NetTestProcess& process, uint32_t timeoutMs);

    /** 向已登记的驻留进程发停止信号，不能创建未经本夹具登记的停止文件
    @param [in] name launch时的本批次名称
    */
    void stop(const std::string& name);

    /** 启动真实服务端，端口0表示由系统分配
    @param [in] name 本批次唯一名称
    @param [in,out] port 输入监听端口；成功后写实际端口
    @return 借用的服务端进程
    */
    NetTestProcess& server(const std::string& name, uint32_t& port);

    /** 启动真实业务服务，并核对就绪PID确为自有进程
    @param [in] name 本批次唯一名称
    @param [in] gateway 服务端网关的实际PID
    @return 借用的业务服务进程
    */
    NetTestProcess& service(const std::string& name, uint32_t gateway);

    /** 启动真实桌面网关，使用本批次独立缓存和停止文件
    @param [in] name 本批次唯一名称
    @param [in] port 自有服务端监听端口
    @return 借用的客户端网关进程
    */
    NetTestProcess& client(const std::string& name, uint32_t port, bool replace = false, bool normalStartup = false);

    /** 读取当前完整代次并核对真实自有进程树，不能以旧日志或PID单值推断就绪
    @param [in,out] root 创建Guard的本批命令进程，已退出时仍持有后代作业
    @param [in] previous 有值时必须观察到不同的完整Manager身份和更大的launch
    @return 真实本地STARTED快照，超时/错误抛出测试异常；不代表业务TLS就绪
    */
    NetSenderGatewayRuntime clientRuntime(NetTestProcess& root, const NetSenderGatewayRuntime* previous = nullptr);

    /** 校验真实公开命令的完整绑定回执与同一监督快照
    @param [in,out] command 已正常退出的公开Guard命令
    @param [in] runtime 当前经真实进程树核验的快照
    @param [in] business 显式登记的预期业务PID，必须仍在运行
    */
    void clientReceipt(NetTestProcess& command, const NetSenderGatewayRuntime& runtime, uint32_t business);

    /** 手工常驻复用只报告当前实例，不生成命令进程的业务绑定回执
    @param [in,out] command 已正常退出的手工Guard命令
    @param [in] runtime 当前经真实进程树核验的快照
    */
    void clientManualReceipt(NetTestProcess& command, const NetSenderGatewayRuntime& runtime);

    /** 手工命令首次启动、无业务覆盖及destroy后显式重启，不登记短命命令
    @param [in] port 本测试真实回环Server端口
    */
    void manualClientStartup(uint32_t port);

    /** 为本测试父进程生成真实业务绑定参数，不直接修改控制记录
    @param [in] request 本次非空且唯一请求号
    @return 带完整PID、出生身份和请求号的公开参数
    */
    std::vector<std::string> clientArguments(const std::string& request);

    /** 请求本批客户端栈优雅销毁并核验实际整树退出
    @param [in,out] root 创建该Guard的命令进程，所有后代均归本夹具
    @param [in] name 唯一退出命令日志名称
    */
    void destroyClient(NetTestProcess& root, const std::string& name);

    /** 与number同样严格地读取非零64位字段，用于出生身份、资格和代次
    @param [in] line,key 完整回执行及带等号的字段名
    @return 无溢出的完整值；错误抛出测试异常
    */
    static uint64_t number64(const std::string& line, const std::string& key);

    /** 当前客户端Guard入口的八命令并发、常驻复用、覆盖、两代身份和崩溃恢复
    */
    void clientSingleton();

    /** 客户端替换及服务端替换后验证实际业务回调、新代次和完整请求回应
    */
    void replacement();

    /** 真实进程的并发复用、默认启动语义、替换、崩溃释放和守护恢复；不复制生产实现
    */
    void singleton();

    /** 验证GUI驻留、守护、双次崩溃业务恢复、会话结束、部署及可逆登录项
    */
    void background();

    /** 验证中文空格部署、同级目录优先和缺失文件；前提为客户端租约空闲
    @param [in] port 本测试服务端的监听端口
    */
    void deployments(uint32_t port);

    /** 验证安装、重复卸载登录项，退出前恢复原值及类型
    */
    void startup();

    /** 运行独立业务服务和业务测试程序的真实网关联调，不修改业务工程
    @param [in] serverExecutable 配套LumaPlayerServer候选映像
    @param [in] testExecutable 配套LumaPlayerServerTest候选映像
    */
    void luma(const std::string& serverExecutable, const std::string& testExecutable);

    /** 等待指定作业里的候选网关恢复，核对只有一个新就绪的网关实例
    @param [in] root 拥有守护及恢复后代的启动进程
    @param [in] previous 已确认故障的完整旧代快照
    @return 新就绪网关PID；期限内未恢复或多实例时抛出测试异常
    */
    uint32_t recovered(NetTestProcess& root, const NetSenderGatewayRuntime& previous);

    /** 证明本次作业中的指定映像已经全部退出，包括守护启动的后代
    @param [in] root 本次启动的根进程
    @param [in] filename 候选目录内映像名
    @param [in] timeoutMs 检查期限
    */
    void descendantsStopped(NetTestProcess& root, const std::string& filename, uint32_t timeoutMs);

private:
    // 候选程序所在目录，整个夹具期间保持不变
    std::string m_binaries;
    // 本批次独占目录，不复用旧日志或节点身份
    std::string m_output;
    // 自建直接子进程的唯一所有权
    std::vector<std::unique_ptr<NetTestProcess>> m_children;
    // 已登记且尚未成功发布停止请求的常驻进程名
    std::vector<std::string> m_residents;
    // 已执行显式收尾检查；析构不再次延长失败期限
    bool m_finishAttempted;
    // 首次显式收尾结果，不受兜底强制清理改变
    bool m_finishPassed;
};

// 单次多进程测试的环境借用；必须晚于本批子进程析构。
class ProcessSuiteScope
{
public:
    /** 生成作用域并发布给随后创建的子进程；无法设置时抛出测试失败
    @param [in] output 入口已独占创建的绝对输出目录，控制文件仅写入其control子目录
    */
    explicit ProcessSuiteScope(const std::string& output);

    /** 仅在本批全部自有进程树已确认退出后清理租约文件
    @return POSIX租约清理成功时true；Windows不产生租约文件
    */
    bool cleanup();

    /** 恢复进入测试前的作用域和上游端口；失败记录到标准错误
    */
    ~ProcessSuiteScope();

private:
    /** 更新测试作用域环境变量
    @param [in] value 32位十六进制作用域；空字符串移除变量
    @return 环境变量更新是否成功
    */
    static bool set(const std::string& value);

    /** 禁止复制环境借用责任
    @param [in] other 不可复制的作用域
    */
    ProcessSuiteScope(const ProcessSuiteScope& other) = delete;

    /** 禁止覆盖环境借用责任
    @param [in] other 不可赋值的作用域
    @return 本操作已禁用
    */
    ProcessSuiteScope& operator=(const ProcessSuiteScope& other) = delete;

private:
    // 进入前作用域；空串表示变量未设置或为空。
    std::string m_previous;
    // 进入前上游端口；退出时恢复，不保留本轮动态端口。
    std::string m_port;
    // 进入前控制根；子进程结束后恢复。
    std::string m_root;
    // 本对象独占的作用域，子进程不得另行替换。
    std::string m_token;
};