#pragma once
#include "NetSender/NetSenderAPI.h"
#include <atomic>
#include <stdint.h>
#include <string>
#include <vector>

// 独立Guard命令进程；业务正常接入由NetSender封装，业务登记使用固定完整业务身份，手工启动不登记
class NetClientGuardCommand
{
public:
    /** 构造空命令，不创建控制对象或子进程 */
    NetClientGuardCommand();

    /** 回收本命令创建的短命bootstrap；Windows监视可关闭，不终止已接管的Guard */
    ~NetClientGuardCommand();

    /** 校验全部命令后执行；internal daemon才运行持续监督
    @param [in] arguments 不含argv[0]的UTF8参数
    @param [in] signal 当前独立入口的停止位，覆盖本次调用
    @return 正常0，运行错误1，参数错误2
    */
    int run(const std::vector<std::string>& arguments, const std::atomic<bool>& signal);

private:
    /** 完整解析生命周期参数，剩余参数交给Manager配置解析器
    @param [in] arguments 命令参数
    @return 合法且没有重复/冲突项时true
    */
    bool parse(const std::vector<std::string>& arguments);

    /** 公开命令按显式业务身份登记/解绑；手工启动仅复用或创建真实Guard
    @param [in] signal 命令停止位
    @return 正常0，运行失败1
    */
    int control(const std::atomic<bool>& signal);

    /** 普通常驻命令观察到其他 Guard 后立即返回复用回执。
    @param [in] runtime 最近一次完整控制快照
    @param [in] signal 命令停止标志
    @return 写出活动实例回执为0，查询或输出失败为1
    */
    int present(const NetSenderGatewayRuntime& runtime, const std::atomic<bool>& signal);

    /** 创建本程序的daemon/bootstrap；固定epoch，不刷新旧请求
    @param [in] epoch 初次完整快照代次
    @return OS创建成功true；监视直接交给本对象，异常不得遗失
    */
    bool spawn(uint64_t epoch);

    /** 仅回收短命bootstrap或观察Windows子进程，不停止Guard
    @return 1已退出，0仍活动，-1实际查询失败
    */
    int32_t pollChild();

#ifndef _WIN32
    /** POSIX新bootstrap监督自己fork的子进程，直到公开命令确认本代、独立内部启动完成移交或子进程实际退出
    @param [in] child 尚未wait的本进程直接子PID，不能用外来PID
    @param [in] signal bootstrap的协作停止位
    @return 已移交持续监督或子进程正常取消0，失败1
    */
    int waitBootstrap(uint32_t child, const std::atomic<bool>& signal);
#endif

    /** 禁止复制唯一子监视
    @param [in] other 原对象
    */
    NetClientGuardCommand(const NetClientGuardCommand& other);

    /** 禁止赋值唯一子监视
    @param [in] other 原对象
    @return 不提供实现
    */
    NetClientGuardCommand& operator=(const NetClientGuardCommand& other);

private:
    // 本进程串行使用的控制存储；默认只在run中按动作打开
    NetSenderGatewaySupervisor m_control;
    // 原始配置完整校验后规范化，供新Manager和错误恢复使用
    std::vector<std::string> m_arguments;
    // 本次公开生命周期动作，缺省常驻启动
    NetSenderGatewayControl m_action;
    // 公开只读查询；业务命令未收到就绪回执时可取回有效登记票据。
    bool m_queryTicket;
    // 0公开命令、1Windows daemon、2POSIX bootstrap
    uint32_t m_internal;
    // 原始请求绑定的业务PID；手工启动为0，不以短命代办进程替代业务身份
    uint32_t m_business;
    // 与m_business对应的完整OS创建身份
    uint64_t m_birth;
    // 解绑时调用者提供的一次性资格
    uint64_t m_ticket;
    // 内部子进程启动请求的固定代次
    uint64_t m_epoch;
    // 公开启动最初观察的注册序号，手工内部入口未提供时为UINT64_MAX。
    uint64_t m_startRevision;
    // 区分内部紧凑业务意图与旧形式的手工epoch参数。
    bool m_hasStartBinding;
    // 只允许未显式解绑的业务自动接入。
    bool m_automatic;
    // 显式启动幂等请求号
    std::string m_request;
    // 内部启动携带的公开命令完整身份；公开控制阶段设置为自身。
    uint32_t m_commandPid;
    // 与m_commandPid对应的完整创建身份。
    uint64_t m_commandBirth;
    // 本程序和同目录Manager的绝对路径
    std::string m_executable;
    // 已核验存在的同目录Manager路径
    std::string m_manager;
    // 本命令创建的唯一直接子进程监视
    uint64_t m_monitor;
#ifndef _WIN32
    // 公开命令失败或异常时通知尚未完成移交的自有 bootstrap，然后回收。
    bool m_cancelBootstrap;
#endif
    // 对应监视的直接子PID，不用作Manager PID
    uint32_t m_childPid;
    // poll实际观察到的退出码，尚未退出时0
    int32_t m_childCode;
};