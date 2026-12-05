#pragma once
#include <atomic>
#include <stdint.h>
#include <thread>

// 真实接收器停止暂时受阻时的网关析构回归；每个场景独占子进程
class NetClientStopTest
{
public:
    /** 分别检查协议2/3正常析构和异常展开，子进程有独立期限及进程树回收
    @return 四个实际资源场景均收敛时0，其他非零
    */
    static int run();

    /** 隐藏子进程入口，实际登记器记录竞争不替换生产停止实现
    @param [in] opaque true测试透明协议3，false测试协议2
    @param [in] unwind true通过受控异常展开触发析构，false正常作用域结束
    @return 析构后接收区、回调登记及工作线程均回收时0，其他非零
    */
    static int child(bool opaque, bool unwind);
};

// 子进程独占的实际登记器竞争门，拥有所有参与线程
class ClientStopGate
{
public:
    /** 初始未阻塞，数组默认不拥有线程
    */
    ClientStopGate();

    /** 异常路径也先解除闸门，回收自建线程，再撤销借用本对象的配置
    */
    ~ClientStopGate();

    /** 配置四条实际操作记录及增长观察，须在接收器启动前执行
    @return 真实配置成功时true
    */
    bool configure();

    /** 在接收器启动后占满四条记录；启动异常先放行，避免网关析构等待本门
    @return 全部四条实际登记均阻塞时true，五秒未达到时false
    */
    bool start();

    /** 可重复的同步回收；只停止本门创建的空工作线程
    */
    void release();

private:
    // 仅竞争阶段才允许回调阻塞
    std::atomic<bool> m_armed;
    // 所有异常路径都发布放行
    std::atomic<bool> m_open;
    // 到达实际登记增长回调的数量
    std::atomic<unsigned> m_entered;
    // 四条登记调用线程和单独的放行线程
    std::thread m_threads[4];
    // 仅解除阻塞，不代替网关执行停止
    std::thread m_releaser;
    // join后读取本门拥有的工作线程编号
    uint32_t m_ids[4];
};