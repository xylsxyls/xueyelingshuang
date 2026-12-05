#pragma once

// ID 212 内部追加的稳定场景编号，保留原0至12场景及其编号。
enum NetDirectoryCacheShutdownScenario
{
    // OpenTemp在途停止，之后成功回报临时文件能力号。
    NET_DIRECTORY_CACHE_SHUTDOWN_OPEN_OK = 13,
    // OpenTemp在途停止，之后回报取消且未创建临时文件。
    NET_DIRECTORY_CACHE_SHUTDOWN_OPEN_CANCELLED = 14,
    // Write在途停止，之后成功回报完整写入长度。
    NET_DIRECTORY_CACHE_SHUTDOWN_WRITE_OK = 15,
    // Write在途停止，之后回报取消且未写入字节。
    NET_DIRECTORY_CACHE_SHUTDOWN_WRITE_CANCELLED = 16,
    // Publish在途停止，之后成功回报已提交缓存。
    NET_DIRECTORY_CACHE_SHUTDOWN_PUBLISH_OK = 17,
    // Publish在途停止，之后回报取消。
    NET_DIRECTORY_CACHE_SHUTDOWN_PUBLISH_CANCELLED = 18
};

/** 通过受控文件后端核对缓存的背压、畸形完成和停机回收
测试设计：保留原13个场景及实际生产调用；追加13至18，均属ID 212瞬时测试。
前置与触发：每项独立open/queue/poll至指定异步阶段，再queue一份更新快照；
shutdown之后才释放原请求的成功或取消完成，done继续保持false。
独立预期：不得提前stopped/uninit/析构，不接纳queue/open，不提交下一阶段；
重复shutdown只通知一次，后端复制的写正文保持有效，takeLoaded不交付旧候选。
观察边界：停止前建立请求身份和资源计数，完成前及晚完成后各推进两次poll；
只有后端done后才归还资源一次，随后重复poll/shutdown及对象析构不重复归还。
恢复：同一对象重新open后不重放待写快照，新快照可完成OpenTemp/Write/Publish。
隔离与清理：沿用--isolated-file-case=cache；无随机等待、无线程及真实磁盘操作，
每个场景独立后端，隔离进程沿用原10000毫秒超时保护。未编译、未运行时不得记为通过。
覆盖边界：Publish已接纳时允许成功晚回报，不要求撤销已经发生的磁盘副作用；
后端done是资源收敛信号，此替身不证明真实句柄关闭、临时文件删除或磁盘原子性。
*/
class NetDirectoryCacheTest
{
public:
    /** 运行独立用例并将失败交给统一测试入口
    */
    static void run();

public:
    /** 核对生产接口的边界和资源收尾
    @return 0通过，非0断言失败
    */
    static int check();
};