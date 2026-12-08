#pragma once
#include <atomic>
#include <csignal>
#ifdef _WIN32
#include <Windows.h>
#endif

/** 服务正常停止的OS适配；处理器只置位，网络/worker由main按原有顺序回收 */
class BatchPrinterServerSignal
{
public:
    /** 在main安装停止通知，无线程、无文件或网络资源；失败可查询installed */
    BatchPrinterServerSignal();
    /** main已回收线程后恢复本次取得的处理器 */
    ~BatchPrinterServerSignal();
    /** 返回安装是否成功；失败不进入服务循环 */
    bool installed() const;
    /** main有限轮询读取退出意图，不在处理器内join或拆资源 */
    bool requested() const;
private:
    /** POSIX/C信号入口，仅写sig_atomic_t停止标志
    @param [in] signal 系统信号编号
    */
    static void receive(int signal);
#ifdef _WIN32
    /** Windows系统线程入口，仅置原子标志
    @param [in] event 控制台通知
    @return 是否处理此停止通知
    */
    static BOOL WINAPI console(DWORD event);
#endif
    BatchPrinterServerSignal(const BatchPrinterServerSignal&) = delete;
    BatchPrinterServerSignal& operator=(const BatchPrinterServerSignal&) = delete;
    // OS回调没有context；这是运行期通知状态，不是配置或资源单例。
    static volatile std::sig_atomic_t s_signal;
    static std::atomic<bool> s_console;
    typedef void (*Handler)(int);
    Handler m_interrupt;
    Handler m_terminate;
    bool m_installed;
};