#pragma once
#ifndef NET_HOST_EXECUTION_STANDALONE
#include "NetInterface/NetInterfaceAPI.h"
#include "NetWork/NetWorkAPI.h"
#include <atomic>
#include "Semaphore/SemaphoreAPI.h"
#endif
#include <stdint.h>

/** 共同宿主循环的黑盒用例；验证多个通道、空闲、唤醒与回收，不向生产库嵌入测试
*/
class NetHostExecutionTest
{
public:
    /** 执行事件等待与真实回环TCP用例
    @return 0通过，非零为失败步骤
    */
    static int run();

    /** 接入统一测试runner
    失败抛出测试异常
    */
    static void check();

    /** 三个独立子进程共用30秒总预算，验证共享执行者故障时多客户端收敛。
        失败抛出测试异常；不改变235的原有用例。
    */
    static void workerFaults();

    /** 子进程真实宿主故障入口，不修改生产状态。
    @param [in] mode 1 wait负返回，2 wait异常，3 wake异常
    @return 0通过，其他失败；子进程资源不能收回时直接失败退出，避免悬空回调。
    */
    static int workerFault(uint32_t mode);

    /** 在四个独立子进程验证真实worker的等待前/等待内通知和两个漏通知反例
    */
    static void workerWakes();

    /** 隔离子进程内使用真实worker和计数等待宿主
    @param [in] mode 1等待前通知，2进入等待后通知，3只置谓词，4宿主丢弃通知
    @return 正例取得实际许可且反例未误通过时0，其他非0
    */
    static int workerWake(uint32_t mode);

    /** 记录连接号
    @param [in] context 测试接收者
    @param [in] peer 当前通道连接号
    */
    static void connected(void* context, uint64_t peer);

    /** 累计实际收到的字节数
    @param [in] context 测试接收者
    @param [in] peer 当前通道连接号
    @param [in] bytes 回调期间借用的正文
    @param [in] size 本次接收字节数
    */
    static void data(void* context, uint64_t peer, const uint8_t* bytes, uint32_t size);

    /** 接受可写通知但不记录事件；本夹具通过实际收包字节验证发送
    @param [in] context 测试接收者，此回调不读取
    @param [in] peer 当前通道连接号，此回调不读取
    */
    static void writable(void* context, uint64_t peer);

    /** 记录通道终态
    @param [in] context 测试接收者
    @param [in] peer 当前通道连接号
    @param [in] reason 底层关闭原因
    */
    static void closed(void* context, uint64_t peer, int32_t reason);

    /** 初始化观测值
    */
    NetHostExecutionTest();

private:
    /** 在指定资源阶段主动提前返回，核对与真实断言失败相同的自动收尾
    @param [in] failure 0 运行完整路径，1 至 7 在对应资源阶段提前返回
    @param [out] cleaned 作用域退出时记录宿主释放、线程循环恢复和循环回收是否成功
    @return 正常路径 0，主动提前返回 100 加阶段号，其他为实际失败步骤
    */
    static int runWithFailure(uint32_t failure, bool& cleaned);

public:
    // 最后接纳的连接号，仅共同执行者访问
    uint64_t m_peer;
    // 实际接收字节数，按TCP流校验固定正文
    uint32_t m_received;
    // 关闭次数
    uint32_t m_closed;
    // 数据错误或回调中错误接纳重入操作
    bool m_failed;
    // 当前共同循环，回调中验证拒绝嵌套wait和destroy
    void* m_loop;
};

#ifndef NET_HOST_EXECUTION_STANDALONE
/** 只从真实宿主调用注入执行故障，记录本子进程拥有资源的创建、回收和并发观察值
不修改生产执行者、客户端或协议状态；观察者存活至所有借用它的宿主回收完成
*/
struct ExecutionFaultHost
{
public:
    // 本子进程唯一的故障模式，构造后不再修改
    uint32_t m_mode;
    // 主线程在两个请求到达服务后开启；故障回调消费后关闭
    std::atomic<bool> m_armed;
    // wake 模式的真实 wait 回调已进入闸门，允许主线程提交数据
    std::atomic<bool> m_gated;
    // 主线程完成触发提交或开始失败清理时，释放 wait 测试闸门
    std::atomic<bool> m_release;
    // 任意宿主回调发现身份或生命周期违规后保持为真
    std::atomic<bool> m_bad;
    // 故障触发次数，终态必须恰好为一次
    std::atomic<uint32_t> m_fired;
    // 真实宿主执行循环成功创建次数，用于核对两个客户端共用一个循环
    std::atomic<uint32_t> m_loops;
    // 真实宿主执行循环成功销毁次数，最终必须与创建次数一致
    std::atomic<uint32_t> m_loopDestroyed;
    // 真实监听及客户端宿主成功创建总数
    std::atomic<uint32_t> m_hosts;
    // 真实监听及客户端宿主成功销毁总数
    std::atomic<uint32_t> m_hostDestroyed;
    // 当前正在执行的 wake 回调数，销毁循环时必须为零
    std::atomic<uint32_t> m_waking;
    // 当前正在等待或停留测试闸门的 wait 回调数，销毁循环时必须为零
    std::atomic<uint32_t> m_waiting;
    // 唯一一次 createLoop 返回的真实循环身份，借用至循环成功销毁
    std::atomic<void*> m_target;
    // 本故障子进程借用的观察者，启动前安装，确认全部回收后清除
    static ExecutionFaultHost* m_current;

public:
    /** 初始化一次隔离运行的宿主观察状态，尚不启用故障
    @param [in] value 故障模式，1 为 wait 负返回，2 为 wait 抛异常，3 为 wake 抛异常
    */
    explicit ExecutionFaultHost(uint32_t value);

    /** 委托真实循环创建，并记录共享循环身份和成功次数
    @param [out] instance 非空输出地址，接收宿主创建的执行循环，由生产执行者持有
    @return 真实宿主创建结果，0 表示成功
    */
    static int32_t createLoop(void** instance);

    /** 核对等待、唤醒均已退出，再委托真实循环销毁并记录结果
    @param [in] instance 生产执行者请求销毁的非空执行循环，调用成功后不再借用
    @return 真实宿主销毁结果，0 表示成功
    */
    static int32_t destroyLoop(void* instance);

    /** 从真实 wait 入口注入一次等待故障，或为 wake 故障建立提交闸门
    @param [in] instance 本次调用借用的非空真实循环
    @param [in] observed 生产执行者本轮 begin 返回的唤醒序号，正常等待时原样转交
    @param [in] timeoutMs 生产执行者计算的剩余等待毫秒数，正常等待时原样转交
    @return 正常宿主等待结果；模式 1 注入 -1，模式 2 直接抛出测试异常
    */
    static int32_t wait(void* instance, uint64_t observed, uint32_t timeoutMs);

    /** 委托真实唤醒，模式 3 从本入口抛出一次异常，让生产执行者处理故障
    @param [in] instance 生产提交线程请求唤醒的非空真实循环，仅本次调用借用
    */
    static void wake(void* instance);
};

/** 独立记录一个客户端的终态身份、派发线程和通知次数
由子进程主线程持有，回调仅更新原子观察值，客户端销毁成功前保持存活
*/
struct ExecutionFaultClient
{
public:
    // 本子进程通过公开接口创建并最终销毁的客户端句柄，仅主线程修改
    NetWorkClientHandle m_handle;
    // 创建观察者的主线程标识，ready 回调必须来自另一线程
    uint32_t m_mainThread;
    // 首次 ready 观察到的派发线程，result 和 closed 必须保持同一归属
    std::atomic<uint32_t> m_owner;
    // 真实 ready 回调给出的连接代次，供结果及关闭回调核对
    std::atomic<uint64_t> m_generation;
    // 公开 clientBegin 返回的请求编号，在 clientSend 前保存
    std::atomic<uint64_t> m_id;
    // ready 回调次数，本次运行必须恰好一次
    std::atomic<uint32_t> m_ready;
    // 请求终态回调次数，必须在 closed 之前恰好一次
    std::atomic<uint32_t> m_results;
    // 客户端关闭回调次数，本次运行必须恰好一次
    std::atomic<uint32_t> m_closed;
    // 任意客户端回调发现身份、线程、次数或顺序违规后保持为真
    std::atomic<bool> m_bad;

public:
    /** 初始化独立客户端观察者，并记住创建线程以排除主线程派发回调
    */
    ExecutionFaultClient();

    /** 记录真实 TLS 就绪的代次与线程，并校验协商容量
    @param [in,out] context 非空客户端观察者，生命周期覆盖全部异步回调
    @param [in] generation 生产实现发布的非零连接代次
    @param [in] requests 协商后的请求容量，预期为配置值 32
    @param [in] chunk 协商后的分块容量，预期为配置值 4096 字节
    */
    static void onReady(void* context, uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 核对故障将原在途请求以唯一的不可用结果交还原客户端
    @param [in,out] context 非空客户端观察者，生命周期覆盖全部异步回调
    @param [in] generation 结果所属连接代次，必须匹配 ready
    @param [in] id 结果所属请求编号，必须匹配 clientBegin 返回值
    @param [in] product 结果所属产品，预期为已注册服务 101
    @param [in] type 结果所属消息类型，预期为提交值 700
    @param [in] status 请求终态，预期为 NI_RPC_UNAVAILABLE
    @param [in] bytes 回调期间借用的结果载荷，可空；本用例要求零长度，不读取该指针
    @param [in] size 结果载荷字节数，必须为零
    */
    static void onResult(void* context, uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 记录意外业务帧，本用例服务不发送任何响应或推送
    @param [in,out] context 非空客户端观察者，生命周期覆盖全部异步回调
    @param [in] generation 意外帧所属代次，任意代次都判定失败，不再读取
    @param [in] frame 回调期间借用的业务帧，任意帧都判定失败，不解引用该指针
    @return 1，告知派发器本回调已接纳该帧
    */
    static int32_t onFrame(void* context, uint64_t generation, const NetInterfaceFrame* frame);

    /** 核对共享执行者故障关闭客户端，并且原请求结果先于关闭通知到达
    @param [in,out] context 非空客户端观察者，生命周期覆盖全部异步回调
    @param [in] generation 关闭所属连接代次，必须匹配 ready
    @param [in] reason 公开关闭原因，预期为执行者故障映射的 NI_INVALID_STATE
    @param [in] detail 宿主附加诊断值，本用例只约束公开原因，不读取此值
    */
    static void onClosed(void* context, uint64_t generation, int32_t reason, int32_t detail);
};

/** 接收真实路由交付的请求并保持在途，TLS、RPC、身份和路由均由生产实现处理
由子进程主线程持有并通过 poll 同步驱动，不拥有路由器或外部业务资源
*/
struct ExecutionFaultSink : NetEndpointServiceSink
{
public:
    // 完整解析并接受的真实请求数，故障前后都必须恰好为二
    uint32_t m_requests;
    // 两个独立请求体的位标记，位 0 对应首字节 11，位 1 对应首字节 12
    uint32_t m_seen;
    // 遇到错误业务帧或重复请求后保持为真
    bool m_bad;

public:
    /** 初始化无业务响应的服务观察者，后续仅由主线程 poll 驱动
    */
    ExecutionFaultSink();

    /** 接收真实路由交付的请求，核对独立请求体后保持在途，不产生业务响应
    @param [in] endpoint 路由选择的服务端点，本用例只有一个服务，不另行读取此标识
    @param [in] frame 调用期间借用的业务帧，必须为预期请求或清理 CANCEL
    @param [in] origin 调用期间借用的来源信息，客户端归属由各自结果回调独立核对
    @return NI_OK，表示服务接收完毕，并不代表已完成请求
    */
    int32_t send(uint64_t endpoint, const NetInterfaceFrame& frame, const NetEndpointOrigin& origin) override;

    /** 接收服务端点关闭通知，本观察者没有需要回收的外部资源
    @param [in] endpoint 已关闭的服务端点，本用例无需读取该标识
    */
    void close(uint64_t endpoint) override;
};
// 真实worker借用的测试等待宿主；所有门控与许可只属于测试，不替换生产状态机
struct ExecutionWakeHost
{
public:
    // 主线程在worker退出前持有的唯一观察者
    static ExecutionWakeHost* m_current;
    // 工作线程已进入首次等待，供主线程确认测试时序
    Semaphore m_entered;
    // 主线程允许工作线程继续实际等待的许可
    Semaphore m_release;
    // 实际宿主等待消费的通知许可
    Semaphore m_signal;
    // 下一次宿主等待是否为首次，只有首次经过测试门控
    std::atomic<bool> m_first;
    // 首次实际宿主等待是否正在进行
    std::atomic<bool> m_waiting;
    // 首次实际宿主等待是否已完成
    std::atomic<bool> m_done;
    // 首次实际等待是否消费到通知许可
    std::atomic<bool> m_committed;
    // 任意宿主身份或等待失败后保持true
    std::atomic<bool> m_bad;
    // 反例模式下仅记录wake调用而不提交通知许可
    std::atomic<bool> m_drop;
    // 实际宿主wake调用次数
    std::atomic<uint32_t> m_wakes;
    // 实际宿主销毁调用次数
    std::atomic<uint32_t> m_destroyed;

    /** 初始化无通知的测试宿主
    */
    ExecutionWakeHost();

    /** 让真实执行者借用当前测试宿主
    @param [out] instance 接收测试宿主地址，借用至destroy
    @return 当前观察者存在时0，否则-1
    */
    static int32_t create(void** instance);

    /** 此测试宿主不绑定任何网络资源，独立worker进入前没有前任宿主
    @param [in] instance 当前测试宿主或恢复时的空地址
    @return 空的先前宿主
    */
    static void* exchange(void* instance);

    /** 采样已发生的wake次数，计数许可本身保证提前通知可消费
    @param [in] instance 本轮借用的测试宿主
    @return wake次数快照
    */
    static uint64_t begin(void* instance);

    /** 真实worker调用的等待入口，首次等待在门控后实际消费通知许可
    @param [in] instance 测试宿主
    @param [in] observed begin快照；本宿主通过持久许可保留通知，无需重读此值
    @param [in] timeoutMs 真实执行者传入的有限等待预算
    @return 等待正常结束或超时为0，后端或门控错误为-1
    */
    static int32_t wait(void* instance, uint64_t observed, uint32_t timeoutMs);

    /** 发布实际许可；反例模式只计调用数
    @param [in] instance 测试宿主
    */
    static void wake(void* instance);

    /** 记录执行者停止后的宿主借用结束，不释放主线程对象
    @param [in] instance 测试宿主
    @return 0
    */
    static int32_t destroy(void* instance);
};

#endif