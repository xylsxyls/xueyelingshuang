#pragma once
#include <string>

/** 两个 Cook 进程共用的线程池及 IPC 内存预算。 */
class CookProcessMemory
{
public:
    /** 主线程在创建第一个工作线程或登记 IPC 回调之前调用一次。 */
    static bool configure(std::string& error);

    /** 已登记本进程的接收回调后启动；失败原因可直接回传给父进程。 */
    static bool startReceiver(std::string& error);
};
