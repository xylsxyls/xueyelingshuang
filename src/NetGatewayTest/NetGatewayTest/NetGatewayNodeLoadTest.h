#pragma once

// 通过真实节点路由实现检查容量、快照、预留、重连代次和资源失败。
class NetGatewayNodeLoadTest
{
public:
    /** 在独立子进程执行预期检查，隔离全局堆钩子并向统一runner报告失败
    */
    static void run();

    /** 供独立测试子进程检查受控状态下的生产路由选择和OPEN
    @return 0通过，1失败
    */
    static int check();
};