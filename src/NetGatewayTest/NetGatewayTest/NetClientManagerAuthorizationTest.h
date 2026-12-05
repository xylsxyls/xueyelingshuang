#pragma once
#include "NetTestProcess.h"
#include "NetSender/NetSenderGatewaySupervisor.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <string>
#include <vector>

// 生命周期测试的真实Guard驱动，控制根与全部子进程仅属于当前用例
class NetClientManagerAuthorizationTest
{
public:
    /** 按warm/cycles/faults分组启动三个真实Manager进程，逐代授予许可
    @param [in] root 尚不存在的绝对测试根目录
    @return 全部断言、实际退出、控制映射及文件清理成功时0
    */
    static int run(const std::string& root);

    /** 子代报告已打开控制门，等父进程完成真实grant后再运行Manager
    @param [in] gate 父进程已经创建的共享原子文件
    @param [in] guardPid 父进程真实PID，用于等待期间存活检查
    @return 门与许可查询准备成功时true
    */
    static bool awaitGrant(const std::string& gate, uint32_t guardPid);

    /** 查询当前子代的仍有效许可；用例不改写快照
    @param [in] started true要求本代已发布STARTED，false要求尚未发布
    @return 身份、阶段和ready撤销符合预期时true
    */
    static bool ownsGrant(bool started);

private:
    /** 有界等待子代实际打开门，并持续检查进程未提前结束
    @param [in] gate 父进程拥有的共享映射
    @param [in,out] process 本轮实际子进程
    @return 门已发布且进程仍存在时true
    */
    static bool waitChild(const std::vector<uint64_t>& gate, NetTestProcess& process);
};