#pragma once
// 当前本机透明/TLS运输在总排空期限前后恢复可写的回归。
class NetLocalDrainTest
{
public:
    /** 用真实协议输入检查0/非零起点、两种终止状态及三种恢复边界
    */
    static void run();
};