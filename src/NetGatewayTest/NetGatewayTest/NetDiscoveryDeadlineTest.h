#pragma once

// 桌面静态测试使用真实管理TLS、实例字节宿主与独占缓存文件；不配置全局宿主。
class NetDiscoveryDeadlineTest
{
public:
    /** 运行当前SDK迟到应答反例及生产源码的精确期限边界，总期限20秒；失败抛出异常
    */
    static void run();
};