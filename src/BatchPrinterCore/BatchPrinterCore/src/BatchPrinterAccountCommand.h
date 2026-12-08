#pragma once
#include <stdint.h>

/** 一次有界用户命令；构造不执行业务，密码随副本销毁擦除
*/
struct BatchPrinterAccountCommand
{
    /** 清空命令输入，尚未接纳业务
    */
    BatchPrinterAccountCommand();
    /** 擦除该副本拥有的密码
    */
    ~BatchPrinterAccountCommand();
    // Account既有命令编号，0表示当前没有待执行命令
    uint32_t m_operation;
    // 提交时所见的身份及订单快照版本；过期的命令不能交给新会话。
    uint64_t m_revision;
    // UTF8账号名副本；不代表已经获得合法身份
    char m_login[65];
    // 仅在本次操作期间持有的密码副本，用完或析构时擦除
    char m_password[129];
    // 用户输入的答案副本，服务端负责判题和发放
    char m_answer[17];
};