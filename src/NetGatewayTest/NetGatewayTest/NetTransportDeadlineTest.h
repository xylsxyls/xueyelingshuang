#pragma once

// 运输期限的私有源码回归，不打开网络、不改生产时钟或成功状态。
class NetTransportDeadlineTest
{
public:
    /** 验证启动边界、过期队首禁止重试及后继记录的独立背压期限
    */
    static void run();
};