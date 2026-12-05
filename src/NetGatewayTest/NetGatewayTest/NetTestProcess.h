#pragma once
#include <cstdint>
#include <string>
#include <vector>
#ifndef _WIN32
#include "NetTestProcessSupervisor.h"

// Temporary POSIX launch descriptors; ownership is transferred only after spawn.
class NetTestPosixDescriptors
{
public:
    /** Initialize an empty descriptor collection
    */
    NetTestPosixDescriptors();

    /** Close all descriptors whose ownership was not transferred
    */
    ~NetTestPosixDescriptors();

    /** Track a valid descriptor; return the input unchanged
    @param [in] value Descriptor returned by pipe/open/dup, or -1
    @return The supplied descriptor
    */
    int keep(int value);

    /** Transfer one descriptor to its long-lived owner
    @param [in] value Tracked descriptor to stop closing
    */
    void release(int value);
private:
    /** Descriptor ownership cannot be copied
    @param [in] other Source whose ownership must remain unique
    */
    NetTestPosixDescriptors(const NetTestPosixDescriptors& other);

    /** Descriptor ownership cannot be assigned
    @param [in] other Source whose ownership must remain unique
    @return No implementation is provided
    */
    NetTestPosixDescriptors& operator=(const NetTestPosixDescriptors& other);
private:
    // At most eight temporary endpoints are created by one launch.
    int m_values[12];
    // Number of occupied tracking slots, including transferred slots.
    int m_count;
};
#endif

// 测试子进程的唯一拥有者；不借用业务进程，不按进程名结束程序
class NetTestProcess
{
public:
    /** 创建未启动的进程观察器
    */
    NetTestProcess();

    /** 回收本对象创建的进程及其输出句柄，未退出时先终止；Windows同时回收作业内后代
    */
    ~NetTestProcess();

    /** 不经shell启动一次测试子进程；只允许未使用的对象
    @param [in] executable 绝对可执行路径
    @param [in] arguments 独立原始参数，不预先添加shell引号
    @param [in] logFile 不存在的绝对日志路径，父目录已创建
    @param [in] normalStartup Windows不强制隐藏或禁用控制台，用于检查GUI程序自身的启动行为
    @param [in] windowsWorkingDirectory Windows子进程的绝对工作目录；空串继承父目录，其他平台只接受空串
    @return 启动及所有权登记成功返回true；失败返回false，已创建的挂起子进程仍由本对象保留并重试回收
    */
    bool start(const std::string& executable, const std::vector<std::string>& arguments,
        const std::string& logFile, bool normalStartup = false, const std::string& windowsWorkingDirectory = std::string());

    /** 查询本次Windows作业内仍存活的指定映像，不按全局进程名推断测试所有权
    @param [in] executable 候选映像绝对路径
    @param [out] processes 本次作业内匹配的存活PID，只用于观察
    @return 成功完成作业和映像查询返回true；已确认成员的映像查询失败时，全调用共享一秒退出观察预算，
    仅同一句柄已退出才排除；未知成员、仍存活或等待失败均返回false；非Windows返回false
    */
    bool ownedProcesses(const std::string& executable, std::vector<uint32_t>& processes) const;

    /** 在同一个内核句柄上核对作业归属和映像，再模拟本测试后代崩溃
    @param [in] process 由ownedProcesses观察的PID
    @param [in] executable 必须匹配的候选映像绝对路径
    @param [in] identity 先前确认的完整创建身份，同一句柄再次核对；0拒绝
    @return 确认归属、实例身份、终止并等待退出成功返回true
    */
    bool terminateOwned(uint32_t process, const std::string& executable, uint64_t identity) const;

    /** 查询本对象创建的进程；退出后重复查询保持同一结果
    @param [out] exitCode 正常退出码或负的POSIX信号编号
    @return 1已经退出，0仍运行，-1观察失败
    */
    int32_t poll(int32_t& exitCode);

    /** 等待真实退出，超时不会当作成功或自动丢弃进程
    @param [in] timeoutMs 总期限，0只检查一次
    @param [out] exitCode 仅返回1时有效
    @return 1已经退出，0超过期限，-1观察失败
    */
    int32_t wait(uint32_t timeoutMs, int32_t& exitCode);

    /** 等待测试拥有的进程树全部退出，不能把父进程退出当作整棵树已清理
    @param [in] timeoutMs 等待Windows作业或POSIX监督器排空的总期限
    @return 1全部退出，0仍有后代，-1未启动或树观察失败
    */
    int32_t waitTree(uint32_t timeoutMs);

    /** 共享同步等待判定，每次观察前后检查总期限；零期限只进行一次即时查询
    @param [in] timeoutMs 单调毫秒总期限
    @param [in] observe 返回 1 完成、0 待定、-1 错误的同步观察
    @param [in] clock 单调毫秒时钟
    @param [in] sleep 只在仍待定时执行的协作等待
    @return 1 期限内完成、0 超时或仍待定、-1 观察错误
    */
    template<class Observe, class Clock, class Sleep>
    static int32_t waitObserved(uint32_t timeoutMs, Observe observe, Clock clock, Sleep sleep);

    /** 终止并回收仅本对象创建的子进程；正常已退出时不重复结束PID
    @return 进程已退出且被回收返回true
    */
    bool terminate();

    /** 终止并确认本对象拥有的整棵测试进程树退出，失败保留所有权供重试
    @return 全部后代已退出且根进程已回收返回true；未创建进程时也返回true
    */
    bool terminateTree();

    /** 读取本次日志；超过预算或读取失败时保留原输出
    @param [out] text UTF8日志，不解释测试成功标记
    @return 完整读取且不超过16MiB返回true
    */
    bool output(std::string& text) const;

    /** 查询启动时记录的进程号，用于核对就绪日志身份
    @return 0表示未创建进程；启动后续步骤失败也保留已创建的 PID 供观察
    */
    uint32_t pid() const;

    /** 查询本对象所创建进程的完整出生身份，Windows从保留句柄读取，已退出仍有效
    @param [out] birth 成功写入完整OS身份，失败保持；POSIX只支持本代进程仍活动时查询
    @return 取得自有实例身份时true
    */
    bool identity(uint64_t& birth) const;

private:
    /** 即时观察本对象拥有的进程树；不引入新的等待期限
    @return 1 全部回收、0 尚有活动后代、-1 未启动或观察失败
    */
    int32_t pollTree();

    /** Windows在恢复主线程前绑定测试作业，保证超时后的后代进程也有明确所有者
    @param [in] executable 绝对可执行路径
    @param [in] arguments 独立UTF8参数
    @param [in] logFile 本次新日志路径
    @param [in] normalStartup 不覆盖被测程序的窗口和控制台行为
    @param [in] workingDirectory 子进程绝对工作目录；空串继承父目录
    @return 全部句柄及作业建立完成并已恢复运行返回true
    */
    bool startWindows(const std::string& executable, const std::vector<std::string>& arguments,
        const std::string& logFile, bool normalStartup, const std::string& workingDirectory);

#ifndef _WIN32
    /** Start the separate POSIX supervisor via posix_spawn
    @param [in] executable Absolute target executable path
    @param [in] arguments Unquoted original arguments
    @param [in] logFile Exclusive output file path
    @return True after the supervisor acknowledges target ownership
    */
    bool startPosix(const std::string& executable, const std::vector<std::string>& arguments,
        const std::string& logFile);

    /** Drain validated status records; EOF before DRAINED is failure
    @return True while the protocol remains valid
    */
    bool observePosix();

    /** Reap only this object's directly spawned supervisor
    @return True after waitpid observes completion; failure remains cached
    */
    bool reapPosix();
#endif

private:
    /** 禁止复制进程及句柄所有权
    @param [in] other 不允许复制的观察器
    */
    NetTestProcess(const NetTestProcess& other);

    /** 禁止重复拥有同一子进程
    @param [in] other 不允许赋值的观察器
    @return 不提供实现
    */
    NetTestProcess& operator=(const NetTestProcess& other);

private:
    // Windows为本对象创建并保留的进程内核句柄；其他平台不用
    uint64_t m_monitor;
    // Windows专用测试作业；关闭时仅终止该作业继承树中的进程
    uint64_t m_job;
    // 仅本对象启动的PID；POSIX在waitpid回收之前不允许被系统复用
    uint32_t m_pid;
    // 已观察并缓存退出事实，不再次查询可能复用的POSIX PID
    bool m_exited;
    // 缓存的真实退出状态
    int32_t m_exitCode;
    // 本次独占创建的输出文件
    std::string m_logFile;
#ifndef _WIN32
    // Directly spawned supervisor PID, never used for signaling.
    int32_t m_supervisor;
    // Exclusively owned writer; closing requests recursive cleanup.
    int m_control;
    // Nonblocking reader of the supervisor's fixed status records.
    int m_status;
    // DRAINED was received after the root exit record.
    bool m_treeExited;
    // The direct supervisor has been reaped or waitpid failed permanently.
    bool m_supervisorReaped;
    // Sticky protocol, ownership, or cleanup failure; never cleared by EOF.
    bool m_observationFailed;
    // Number of bytes collected for the current partial status record.
    uint32_t m_messageBytes;
    // Fixed record buffer; no production or network protocol uses this type.
    NetTestSupervisorMessage m_message;
#endif
};

#include "NetTestProcess.inl"