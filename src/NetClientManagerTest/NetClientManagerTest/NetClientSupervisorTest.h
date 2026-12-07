#pragma once
#include "CSystem/CSystemAPI.h"
#include <functional>
#include "../../NetGatewayTest/NetGatewayTest/NetTestProcess.h"
#include "NetSender/NetSenderAPI.h"

// 仅重定向本测试进程的系统公共目录；生产Supervisor、Registry和原子实现均继续实际执行
class NetClientSupervisorTestSystem : public CSystem
{
public:
    /** 返回父测试独占创建的根目录，不接触正式网关位置
    @return 当前测试已设置的完整目录，未设置为空
    */
    static std::string sharedApplicationDataDirectory();
    // 非零时仅该实例的系统身份临时无法核实，其他查询仍使用操作系统。
    static uint32_t m_unobservablePid;
    /** 返回指定实例的真实或注入的三态身份查询结果。 */
    static int32_t processInstanceState(uint32_t pid, uint64_t birth);
    /** 在真实快照提交前插入一次竞争写入，随后执行原始 CAS。 */
    static int32_t compareExchangeSharedAtomicFile(const std::vector<uint64_t>& state, uint32_t index,
        uint64_t& expected, uint64_t desired);
    // 仅当前串行用例设置；调用前移出以允许竞争写入正常使用同一钩子。
    static std::function<void()> m_beforeCommit;
    // 在独立停机测试宿主拒绝快照的最终提交，读操作仍访问真实存储。
    static bool m_rejectSnapshotCommit;
#ifdef _WIN32
    // 单次模拟已提交的映射暂时无法刷盘，旧快照仍是重启依据。
    static bool m_failNextSnapshotFlush;
    // 模拟新正文尚未写稳的失败，验证 head 保持上次已提交代次。
    static bool m_failNextBodyFlush;
    /** 对指定快照正文注入一次刷新失败，其他文件使用系统实现。 */
    static bool flushFileHandle(intptr_t file, uint32_t* error = nullptr);
    /** 指定提交失败一次，其余调用实际同步映射及文件缓存。 */
    static bool flushSharedAtomicFile(const std::vector<uint64_t>& state);
#endif
    // 一次性拒绝已实际创建的 Manager 身份读取，记录注入次数。
    static bool m_failChildIdentity;
    static uint32_t m_childIdentityFailures;
    /** 故障注入之外使用操作系统的完整进程身份。 */
    static bool processIdentity(uint32_t pid, uint64_t& birth);
    // 捕获公开命令的单行票据查询结果，空指针时原样输出。
    static std::string* m_ticketOutput;
    /** 读取真实快照；指定时复制一次读句柄，模拟同版本另一个读者尚未退出。 */
    static bool readFileHandle(intptr_t file, uint64_t offset, uint8_t* bytes, uint32_t size,
        uint32_t* received, uint32_t* error = nullptr);
    // 仅由当前快照测试串行设置，指向保存真实读句柄副本的变量。
    static intptr_t* m_snapshotReader;
    // 首次授权检查转交系统，第二次检查使用指定的0（已退出）或-1（读取失败）。
    static int32_t m_guardObservation;
    // 非零时由本子夹具记录实际进入的Guard身份查询次数。
    static uint32_t m_guardReads;
    // 仅业务登记失败用例拒绝创建内部Guard。
    static bool m_rejectStartup;
    // 在测试命令观察空闲后，让独立资格先提交，再报告本次创建已接纳。
    static std::function<bool()> m_competingStart;
#ifndef _WIN32
    // POSIX 取消用例以短命系统 sleep 代替排队的 bootstrap，记录真实 wait 状态。
    static bool m_cancelProbe;
    static int32_t m_probeExit;
    /** 记录本用例自建子进程的实际退出码，沿用真实监视与 waitpid。 */
    static int32_t pollProcessMonitor(uint64_t monitor, int32_t& code);
#endif
    // 回执用例在首个意外等待时结束，防止未就绪的竞争赢家挂住用例。
    static std::atomic<bool>* m_stopOnWait;
    /** 拒绝时返回系统权限错误并清零输出，其他场景转交真实创建接口。 */
    static uint32_t startChildProcess(const std::string& executable, const std::vector<std::string>& arguments,
        uint32_t& pid, uint64_t& monitor, bool breakaway = false);


    /** 测试Manager目标固定为当前测试EXE，其他路径仍走真实系统拼接
    @param [in] base,name 原路径分量
    @return 本测试Manager目标或真实拼接路径
    */
    static std::string joinPath(const std::string& base, const std::string& name);

public:
    /** 只在手工命令子夹具的最终回执前暂停，事务仍由真实生产命令执行
    @param [in] text,stream 原回执和标准输出
    @return 同步门及实际写出均完成时true
    */
    static bool writeTextOutput(const char* text, FILE* stream);

    /** 只向测试门报告公开命令已进入等待，再执行实际Sleep
    @param [in] milliseconds 原等待毫秒
    */
    static void Sleep(uint32_t milliseconds);

    /** 启动辅助进程仍活动或POSIX已成功移交，不把bootstrap正常退出当成Guard失败
    @param [in,out] process 父测试实际创建的启动进程
    @return Windows仍活动；POSIX仍活动或正常退出时true
    */
    static bool guardLauncherValid(NetTestProcess& process);

    /** 核对控制页中的常驻Guard完整身份，POSIX不能把bootstrap PID当成Guard PID
    @param [in,out] process 父测试实际创建的启动进程
    @param [in] runtime 本测试独占控制根的完整快照
    @return 实际Guard身份与本平台创建方式一致时true
    */
    static bool guardIdentity(NetTestProcess& process, const NetSenderGatewayRuntime& runtime);

    /** 等待启动进程回收及常驻Guard实际退出，并核对该Guard在生产run返回后的测试回执
    @param [in,out] process 父测试实际创建的启动进程及其输出
    @param [in] pid,birth 已从自有控制根核验的常驻Guard完整身份
    @param [in] timeoutMs 本次退出等待上限
    @return 启动进程退出0、Guard真实退出且run返回0时true；查询失败不能当作退出
    */
    static bool waitGuardExit(NetTestProcess& process, uint32_t pid, uint64_t birth, uint32_t timeoutMs);

    /** 只在目标STOP实际发布后、旧快照删除前暂停，不替换CAS或事务结果
    @param [in] path 本次生产快照原清理路径
    @return 原删除结果；测试门超时另行记录并使测试失败
    */
    static bool deleteFile(const std::wstring& path);
    using CSystem::deleteFile;

    // 仅STOP交错子进程持有：0启用、1已提交、2继续、3超时、4业务退出、5业务就绪。
    static std::vector<uint64_t> m_stopCommitState;

    // 仅子夹具设置的共享观察门，空时直接使用系统输出。
    static std::vector<uint64_t> m_manualOutputState;

public:
    // 唯一测试主线程设置；实际子进程从命令行取得同一独占目录
    static std::string m_root;
};