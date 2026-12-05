#pragma once
// 同步交付的内部多次推进均须在运输之前处理固定期限。
class NetDispatchDeadlineTest
{
public:
    /** 实际Dispatch/Submission/Session与受控通道，覆盖两种内部poll和SEND/DATA
    */
    static void run();

    /** Windows Debug单次真实分配失败必须在接纳会话前暴露，允许预连接重新配置恢复
    */
    static void sessionPool();
};