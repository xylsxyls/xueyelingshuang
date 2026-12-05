#pragma once
#ifdef _WIN32
#include <windows.h>
#include <string>

// 只拥有本IPC审计通过CreateProcess写入的句柄，创建前即建立作用域责任。
class NetInterfaceIpcAuditOwner
{
public:
    /** 初始化空进程信息，不启动进程
    */
    NetInterfaceIpcAuditOwner();

    /** 无checkpoint地终止并等待仍运行的自有子进程，关闭线程和进程句柄
    */
    ~NetInterfaceIpcAuditOwner();

    /** 创建隐藏的自有作业子进程，绑定作业之后才允许执行用户入口
    @param [in] executable 当前测试EXE绝对路径
    @param [in,out] command CreateProcess需要的可写命令行
    @param [in] suspended 回归测试保持主线程挂起，正常审计为false
    @return 启动及所有权建立成功返回true，失败对象仍负责清理
    */
    bool start(const wchar_t* executable, std::wstring& command, bool suspended = false);

    /** 读取本用例已创建的进程信息以等待和查询退出码
    @return 只读借用，调用者不得另行关闭其中的句柄
    */
    const PROCESS_INFORMATION& information() const;
    /** 显式收敛自有资源，正常/异常路径共享同一清理实现
    @param [in] waitForExit 等待自有进程的系统函数；回归可注入未确认结果
    @return 自有进程及作业后代均已退出且句柄均关闭时为 true；失败时可重试
    */
    bool close(DWORD (WINAPI *waitForExit)(HANDLE, DWORD) = WaitForSingleObject);
private:
    /** 禁止复制内核句柄的唯一拥有权
    @param [in] other 不可复制的拥有者
    */
    NetInterfaceIpcAuditOwner(const NetInterfaceIpcAuditOwner& other) = delete;
    /** 禁止赋值内核句柄的唯一拥有权
    @param [in] other 不可赋值的拥有者
    @return 禁用，无返回值
    */
    NetInterfaceIpcAuditOwner& operator=(const NetInterfaceIpcAuditOwner& other) = delete;
private:
    // 仅由当前用例的CreateProcess填入；空句柄表示尚未创建或已关闭。
    PROCESS_INFORMATION m_information;
    // 本次创建的独占作业，关闭时只终止该作业内的自有后代。
    HANDLE m_job;
};
#endif