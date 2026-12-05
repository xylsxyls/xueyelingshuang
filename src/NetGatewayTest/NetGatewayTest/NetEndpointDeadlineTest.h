#pragma once

// 当前路由器与握手生产源码的受控时钟回归，测试替身不进入SDK。
class NetEndpointDeadlineTest
{
public:
    /** 验证固定握手与接收期限、PING交付后的完整PONG窗口，以及编码/NOI2准备后的原始请求预算
    */
    static void run();
};