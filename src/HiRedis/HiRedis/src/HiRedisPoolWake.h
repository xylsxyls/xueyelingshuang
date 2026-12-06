#pragma once
#include <atomic>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#endif

/** 每代连接池独占的名额通知和关闭广播
*/
class HiRedisPoolWake
{
public:
    /** 建立系统等待资源，失败可由 ready 查询
    */
    HiRedisPoolWake();

    /** 释放本代所有等待资源
    */
    ~HiRedisPoolWake();

    /** 读取单调时钟的毫秒刻度，用于跨多次唤醒保持同一个截止时间
    @return 单调时钟的毫秒数
    */
    static uint64_t milliseconds();

    /** 两种通知均已建立时返回 true
    @return 等待资源是否可用
    */
    bool ready() const;

    /** 唤醒本代全部等候者，并使后来进入系统等待的线程立即返回
    */
    void stop();

    /** 提示一个或多个等待者重新判断可用名额
    */
    void signal();

    /** 等待系统提示。timeoutMs 为等待毫秒数，负数无限等待；系统错误返回 false
    @param [in] timeoutMs 系统等待的毫秒数，负数表示无限等待
    @return 等待、超时或中断后返回 true，系统失败返回 false
    */
    bool wait(int32_t timeoutMs);

public:
    // 在再次检查名额前登记的等待者数量。
    std::atomic<uint32_t> m_waiters;

private:
#ifdef _WIN32
    // 手动复位关闭事件和自动复位名额事件。
    HANDLE m_handles[2];
#else
    // 关闭时写入一个字节并保留，所有等待者都能观察到可读。
    int m_stopPipe[2];
    // 名额提示的非阻塞读端与写端。
    int m_hintPipe[2];

    /** 向非阻塞管道发布一个字节，已有积压提示时允许合并
    @param [in] fd 管道文件描述符
    */
    static void post(int fd);

    /** 建立不会传入 exec 的非阻塞管道，成功返回 true
    @param [out] fds 本进程持有的读写描述符
    @return 读写端及其属性是否建立成功
    */
    static bool openPipe(int (&fds)[2]);

    /** 关闭有效的描述符并将 fd 置为 -1
    @param [in,out] fd 有效时关闭，返回时置为 -1
    */
    static void closeFd(int& fd);

    /** 清理构造过程中取得的全部描述符
    */
    void dispose();
#endif
};