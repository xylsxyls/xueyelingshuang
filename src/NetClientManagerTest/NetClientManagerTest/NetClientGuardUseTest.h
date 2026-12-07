#pragma once
#include "../../NetGatewayTest/NetGatewayTest/NetTestProcess.h"
#include "NetSender/NetSenderAPI.h"
#include "NetWork/NetWorkAPI.h"
#include <memory>
#include <string>
#include <vector>

// 一次真实业务使用资格；票据区分同一进程的多次登记
struct NetClientGuardUseTicket
{
public:
    // 业务PID，不是代办命令PID
    uint32_t m_pid;
    // 操作系统完整创建身份
    uint64_t m_identity;
    // 同一次登记的重试标识
    std::string m_request;
    // Guard确认的本次使用资格
    std::string m_registration;

public:
    /** 初始化未登记的业务身份
    */
    NetClientGuardUseTicket();
};

// 只在关闭回调抛异常，验证等待态和已有peer的C++回调边界一致。
class NetClientGuardThrowListener : public NetTransportListener
{
public:
    /** 清空观察计数 */
    NetClientGuardThrowListener();
    /** 等待屏障关闭期间ready不应发生
    @param [in] peer 代次
    */
    virtual void onReady(uint64_t peer);
    /** 不应出现业务帧
    @param [in] peer 代次
    @param [in] frame 借用帧
    @return true
    */
    virtual bool onFrame(uint64_t peer, const NetInterfaceFrame& frame);
    /** 记录后抛普通C++异常
    @param [in] peer 代次
    @param [in] reason,detail 原因和详情
    */
    virtual void onClosed(uint64_t peer, int32_t reason, int32_t detail);
    // 等待期间的异常事件次数。
    uint32_t m_unexpected;
    // 实际关闭调用次数。
    uint32_t m_closed;
};

// 使用真实 TCP、TLS、应用握手和 RPC 的单连接上游回显，不伪造 READY。
class NetClientGuardColdUpstream : public NetTransportListener
{
public:
    /** 初始化未监听的上游 */
    NetClientGuardColdUpstream();
    /** 停止本例独占的回环监听及连接 */
    ~NetClientGuardColdUpstream();
    /** 登记真实 Libuv 宿主并监听随机回环端口
    @return 成功 NI_OK，否则实际错误
    */
    int32_t start();
    /** 推进真实收发 */
    void poll();
    /** 记录实际 TLS 成功
    @param [in] peer 非零连接号
    */
    virtual void onReady(uint64_t peer);
    /** 处理真实应用握手和单个二进制 RPC
    @param [in] peer 真实连接号
    @param [in] frame 仅本回调借用
    @return false 保留尚未允许的 HELLO，其余按实际接纳结果
    */
    virtual bool onFrame(uint64_t peer, const NetInterfaceFrame& frame);
    /** 记录连接关闭
    @param [in] peer 连接号
    @param [in] reason,detail 终态原因及详情
    */
    virtual void onClosed(uint64_t peer, int32_t reason, int32_t detail);

    // 本例独占的真实传输，停止后才销毁监听者。
    std::unique_ptr<NetTransport> m_transport;
    // 真实服务端应用握手。
    std::unique_ptr<NetInterfaceHandshake> m_handshake;
    // 实际 TLS 连接号。
    uint64_t m_peer;
    // 允许发送握手回复，由父测试显式放行。
    bool m_allow;
    // 已收到真实 HELLO。
    bool m_hello;
    // 任一错误永久置位。
    bool m_failed;
    // 已验证并接纳回显的 RPC 数。
    uint32_t m_echoes;
};

// 真实业务子进程中的一个公开SDK客户端；测试记录只由它的唯一owner推进。
class NetClientGuardSenderConnection : public NetSessionListener
{
public:
    /** 初始无客户端和事件 */
    NetClientGuardSenderConnection();
    /** 只清理本客户端，不隐式stop整个网关 */
    ~NetClientGuardSenderConnection();
    /** 执行测试内部命令；10/11连接，15/16短期限，20等待，22取消终态，23超时，24主动关闭
    @param [in] action 已解析的固定测试命令
    @return NI_OK符合预期，其他失败
    */
    int32_t execute(int32_t action);
    /** 推进实际SDK并验证无重复回调 */
    void poll();
    /** 正例连接活动期间只允许公开 pollGateway 驱动启动
    @return 正例尚未关闭时 true
    */
    bool onlyClientPoll() const;
    /** 推进连接关闭、销毁及最后一次控制资源清理，共用5秒期限。全部完成返回NI_OK。 */
    int32_t shutdown();
    /** 通过真实自动连接等待态检验抛异常后的通道复用
    @return 两次真实connect接纳且各关闭一次时NI_OK
    */
    static int32_t rawShutdown();
    /** 记录实际认证完成
    @param [in] generation,requests,chunk 实际代次和协商额度
    */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);
    /** 此等待测试不提交RPC，收到任何结果都失败
    @param [in] generation,request,product,type,status,bytes,size 实际回调字段
    */
    virtual void onSessionResult(uint64_t generation, uint64_t request, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size);
    /** 等待时不应交付业务帧
    @param [in] generation 代次
    @param [in] frame 完整帧
    @return true消费并记录错误
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);
    /** 核对本代唯一终态
    @param [in] generation 实际代次
    @param [in] reason 原因
    @param [in] detail 详情
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);

private:
    // 只由本子进程SDK创建和销毁。
    NetSenderGatewayState* m_client;
    // 一次connect接纳后的固定非零代次。
    uint64_t m_generation;
    // 独立观察实际ready和close次数，不能从注册表推导。
    uint32_t m_ready, m_closed;
    // 实际关闭原因。
    int32_t m_reason;
    // 任一重复或错误代次/业务回调永久置位。
    bool m_failed;
    // 正例模式才允许一次真实 RPC 响应，等待反例仍拒绝一切结果。
    bool m_success;
    // 已预留的公开请求号。
    uint64_t m_request;
    // 实际通过完整关联和正文校验的结果数。
    uint32_t m_results;
    // 固定二进制正文，借用至提交返回。
    std::vector<uint8_t> m_body;
    // 配置回调借用本对象字段到客户端收敛，避免保存栈上临时指针。
    bool m_limited;
};

// 只调用已自检的隔离Guard产物；唯一拥有本次业务、代办及其后代
class NetClientGuardUseTest
{
public:
    /** 初始化无进程、无目录状态
    */
    NetClientGuardUseTest();

    /** 兜底回收自有进程及独占文件，不操作生产角色
    */
    ~NetClientGuardUseTest();

    /** A stop时B仍在，随后B detach至零不得关闭
    @return 命令、实际生命周期及清理全部符合预期时0
    */
    static int stopThenDetach();

    /** A detach后B有效stop至零关闭
    @return 命令、实际生命周期及清理全部符合预期时0
    */
    static int detachThenStop();

    /** 两业务detach及重复旧stop不得关闭空闲实例
    @return 命令、实际生命周期及清理全部符合预期时0
    */
    static int bothDetach();

    /** 两业务分别stop，只有最后有效stop关闭
    @return 命令、实际生命周期及清理全部符合预期时0
    */
    static int bothStop();

    /** 重复登记去重，旧票据不能撤销同进程的新登记
    @return 票据、实际生命周期及清理全部符合预期时0
    */
    static int lateRelease();

    /** 同一时刻登记两个业务及重复请求，全部回执须属于同一运行代
    @return 同进程去重、跨进程独立及最后停止均正确时0
    */
    static int concurrentRegistration();

    /** 业务异常退出仅回收其登记，不重放先前非最后stop的关闭意图
    @return 死亡回收后保持运行，新的有效最后stop关闭时0
    */
    static int businessExit();

    /** 覆盖后保留另一活业务的使用资格，旧运行实例实际退出
    @return 使用资格连续且最后有效stop正确关闭新代时0
    */
    static int replacementBindings();

    /** 三个真实覆盖命令同时竞争，每个命令只确认自己完成的一次启动
    @return 三份回执属于不同启动子代，最终一代保留业务且正常停止时0
    */
    static int concurrentReplacement();

    /** destroy无视使用者数量，但不得结束业务进程
    @return 客户端关闭、业务存活及自有资源清理均符合预期时0
    */
    static int destroyInUse();

    /** 两个真实业务只通过统一NetSender调用start/stop/detach
    @param [in] detachFirst true先A.detach再B.stop关闭；false先A.stop再B.detach保持
    @return 真实SDK调用、独立进程身份与收尾全部满足预期时0
    */
    static int senderLifecycle(bool detachFirst);
    /** 外部进程模拟双击 Guard，再由两个独立业务通过公开 SDK 登记、解绑和最后停止。
    @return 命令回执、票据及实际进程状态均符合预期时返回0
    */
    static int externalManualLifecycle();
#ifdef _WIN32
    /** 模拟快照78已发布、持久控制页仍指向63，再从外部无参数启动并核对业务生命周期。 */
    static int externalSnapshotRestart();
#endif

    /** STARTED屏障前一次接纳连接，验证取消/超时/销毁隔离
    @param [in] service true服务发现，false直接TLS
    @param [in] mode 0主动close，1固定超时，2另一业务destroy后新start，3原始通道关闭异常后复用
    @return 真实业务、Guard及Manager均符合预期且清理成功为0
    */
    static int senderWaiting(bool service, uint32_t mode);

    /** 一次公开自动 connect 经真实 Guard、Manager、TLS 和 RPC 完成冷启动
    @return 完整响应、唯一关闭和全部自有进程收尾通过为 0
    */
    static int senderColdDirect();

    /** 一次公开服务连接冷启动，经过真实发现、透明中继、业务服务及完整回显
    @return 正例及本批全部进程收尾通过为 0
    */
    static int senderColdService();

    /** 真实业务往返后逐一执行客户端destroy、stop、覆盖，服务端身份和监听保持
    @return 各阶段仍由同一服务端完成新往返，客户端与测试资源均回收时0
    */
    static int serverControlIsolation();

    /** 真实NetSender→客户端网关→服务端→服务链路的有界预热与18组样本
    @return 正文、关联、进程清理及服务端计数一致时0
    */
    static int senderSmallPerformance();

    /** Windows真实启动等待CPU采样，不把文件轮询和身份枚举放进被测业务循环
    @return 采样完整且放行后真实收发、退出和清理通过时0
    */
    static int senderWaitPerformance();

    /** 共享真实冷启动夹具；性能模式输出全部样本并关闭逐包日志
    @param [in] performance 是否执行窗口1/8的轻量计时
    @param [in] waitCpu 是否先保持屏障观察三个进程CPU
    @param [in] controlIsolation 是否在功能模式下核对客户端控制不影响服务端
    @return 所选场景全部通过时0
    */
    static int runColdService(bool performance, bool waitCpu = false, bool controlIsolation = false);

    /** 业务宿主在唯一生命周期线程执行测试请求中的公开NetSender控制
    @param [in] parent 测试父PID，须有完整创建身份
    @param [in] directory 父测试排他创建的绝对目录，只读写本actor的编号请求/结果
    @param [in] actor 0或1，选择本业务命令文件
    @return 明确结束指令时0，父退出或保护期限时1，输入非法时2
    */
    static int senderBusiness(uint32_t parent, const std::string& directory, uint32_t actor);

    /** 真实业务子进程等待父测试退出，最长运行两分钟
    @param [in] parent 父测试PID，必须能取得完整身份
    @return 父进程退出时0，保护期限到达时1，身份非法时2
    */
    static int business(uint32_t parent);

private:
    /** 准备独占目录、作用域、夹具自检及两个实际业务进程
    @param [in] actors 是否准备两个控制业务；性能场景计时结束后再启动
    @return 全部准备成功时true
    */
    bool prepare(bool sender = false, bool actors = true);

    /** 由选定的实际业务进程执行统一SDK控制，不代替其拼Guard命令
    @param [in] actor 0或1
    @param [in] action 统一控制0至4，99仅结束测试业务宿主
    @param [in,out] upstream 可选真实回环上游，等待业务命令期间同步推进
    @return 本次序号、PID、完整身份及实际SDK结果均匹配时true
    */
    bool senderControl(uint32_t actor, int32_t action, NetClientGuardColdUpstream* upstream = nullptr);

    /** 从本批作业枚举实际SDK启动的一套Guard和Manager
    @return 唯一进程对及完整身份均能确认时true；不以回执伪造运行身份
    */
    bool observeSenderRuntime();

    /** 通过实际Guard登记并核对回执和进程身份
    @param [in,out] ticket 实际业务身份；成功写入登记票据
    @return 命令完成且回执及进程身份均匹配时true
    */
    bool attach(NetClientGuardUseTicket& ticket);

    /** 构造真实登记输入，只访问本次独占缓存
    @param [in] ticket 实际业务身份及本次请求号
    @param [in] replace 是否显式要求覆盖
    @return 不经shell的独立参数表
    */
    std::vector<std::string> attachArguments(const NetClientGuardUseTicket& ticket, bool replace);

    /** 检查唯一回执及实际运行身份
    @param [in,out] ticket 成功记录返回的登记资格
    @param [in] output 实际命令完整输出
    @param [in] replacement 是否接纳不同于原实例的新代
    @return 完整身份、运行代次及所有权符合预期时true
    */
    bool acceptReceipt(NetClientGuardUseTicket& ticket, const std::string& output, bool replacement);

    /** 核对回执进程属于本测试的命令树，Windows使用作业和映像确认
    @return 两个运行进程均属于且仅属于本次命令树时true；POSIX仅由隔离宿主担保范围
    */
    bool ownsRuntime();

    /** 提交该票据的stop或detach，不修改被测内部状态
    @param [in] ticket 实际Guard曾确认的登记
    @param [in] stop true执行stop，false执行detach
    @return 命令退出0时true，生命周期结果由后续独立观察确认
    */
    bool release(const NetClientGuardUseTicket& ticket, bool stop);

    /** 执行Guard公开命令，保留命令及后代的全部所有权
    @param [in] options 独立原始参数
    @param [out] output 本命令的完整日志
    @return 十秒内退出0且日志读取成功时true
    */
    bool command(const std::vector<std::string>& options, std::string& output);
    /** 在已验证的业务夹具中核对手工启动回执及真实 SDK 解绑、停止反馈。 */
    bool checkManualLifecycle();

    /** 发起异步命令，先保留其进程树所有权再恢复执行
    @param [in] options 原始独立参数
    @param [out] index 成功写入本轮命令索引，失败保持
    @return 进程已成功启动时true，不表示命令成功
    */
    bool beginCommand(const std::vector<std::string>& options, size_t& index);

    /** 等待已经发起的命令，并保留退出后的后代所有权
    @param [in] index 本轮有效命令索引
    @param [out] output 完整输出，读取失败保持
    @return 十秒内实际退出0且日志读取成功时true
    */
    bool completeCommand(size_t index, std::string& output);

    /** 连续五百毫秒核对同代Guard、Manager及两个业务均存活
    @return 整个观察窗口内均符合预期时true；不把窗口当性能数据
    */
    bool retained();

    /** 等待Guard和Manager实际退出，同时要求两个业务仍存活
    @return 十秒内全部观察符合预期时true
    */
    bool stopped();

    /** 先确认所有命令后代已退出，再清理测试资源
    @return 正常收尾及资源清理成功时true，兜底回收不覆盖失败
    */
    bool finish();

    /** 仅回收本测试拥有的进程、文件和环境变量
    @return 全部回收及恢复成功时true
    */
    bool cleanup();

    /** 创建独立业务子进程，查询完整创建身份
    @param [out] ticket 成功写入实际PID、身份及新的请求标识
    @return 启动和身份核对成功时true
    */
    bool startBusiness(NetClientGuardUseTicket& ticket);

    /** 禁止复制唯一进程所有权
    @param [in] other 不允许复制的源对象
    */
    NetClientGuardUseTest(const NetClientGuardUseTest& other);

    /** 禁止赋值唯一进程所有权
    @param [in] other 不允许复制的源对象
    @return 不提供实现
    */
    NetClientGuardUseTest& operator=(const NetClientGuardUseTest& other);

private:
    // 第一个实际业务的使用资格
    NetClientGuardUseTicket m_a;
    // 第二个实际业务的使用资格
    NetClientGuardUseTicket m_b;
    // 两个真实业务宿主的唯一拥有者
    std::vector<std::unique_ptr<NetTestProcess>> m_businesses;
    // 代办命令及其后代的唯一拥有者，不能因代办退出就提前释放
    std::vector<std::unique_ptr<NetTestProcess>> m_commands;
    // 已排他创建的本轮目录，未创建时为空
    std::string m_directory;
    // 只清理本轮登记的确定文件路径
    std::vector<std::string> m_files;
    // 已自检的隔离Guard绝对路径，禁止退回正式程序
    std::string m_guard;
    // 测试前环境值，收尾原样恢复
    std::string m_previousScope;
    // 测试前的独占控制根环境值
    std::string m_previousRoot;
    // 本轮唯一32位十六进制作用域
    std::string m_scope;
    // 已修改作用域环境且尚未恢复
    bool m_environmentChanged;
    // 测试是否仍要求第二个业务存活；异常退出用例显式改为false
    bool m_expectBusinessB;
    // 业务宿主是否执行统一SDK命令，而非仅等待父进程
    bool m_sender;
    // 两个业务各自单调递增的测试操作序号
    uint32_t m_senderOperations[2];
    // 首次确认的Guard实际PID
    uint32_t m_guardPid;
    // 首次确认的Manager实际PID
    uint32_t m_managerPid;
    // Guard完整创建身份，不能只比较PID
    uint64_t m_guardIdentity;
    // Manager完整创建身份
    uint64_t m_managerIdentity;
};