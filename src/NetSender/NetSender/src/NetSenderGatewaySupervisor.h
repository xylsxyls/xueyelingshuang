#ifndef NET_SENDER_GATEWAY_SUPERVISOR_H
#define NET_SENDER_GATEWAY_SUPERVISOR_H
#include "NetSenderMacro.h"
#include <stdint.h>

// 管理进程使用的无所有权固定布局查询结果；业务只通过NetSender公共门面
struct NetSenderGatewayRuntime
{
    // 当前启动请求隔离代次
    uint64_t m_epoch;
    // 捕获启动请求时使用的登记序号，解绑后旧序号不再允许重绑
    uint64_t m_revision;
    // 当前Manager子代握手号
    uint64_t m_launch;
    // Guard完整创建身份
    uint64_t m_guardBirth;
    // Manager完整创建身份
    uint64_t m_managerBirth;
    // 覆盖等待者完整创建身份
    uint64_t m_replacerBirth;
    // 当前Guard PID，0为空
    uint32_t m_guardPid;
    // 当前Manager PID，0为空
    uint32_t m_managerPid;
    // 已取得覆盖交接资格的Guard PID，0为空
    uint32_t m_replacerPid;
    // 0空闲、1正在启动、2本地运行、3正在收尾
    uint32_t m_phase;
    // 位0待创建/初始化，位1已许可，位2本地已STARTED，位3协议2上游就绪或协议3本机入口可用，位4已撤销旧请求
    uint32_t m_flags;
    // 待确认本次启动的公开命令完整身份；0表示不等待命令确认。
    uint32_t m_commandPid;
    // 与m_commandPid对应的完整创建身份。
    uint64_t m_commandBirth;
};

// Guard和Manager使用的桌面生命周期协议；内部存储及分配均由NetSender提供方创建和释放
// 一个实例只在唯一生命周期线程串行使用；同机不同对象通过原子提交协调，不提供互斥锁
class NetSenderAPI NetSenderGatewaySupervisor
{
public:
    /** 构造无映射上下文，不启动进程
    */
    NetSenderGatewaySupervisor();

    /** 仅释放本对象映射，不代业务stop/detach，不停止任何进程
    */
    ~NetSenderGatewaySupervisor();

    /** 打开固定整机角色与当前boot的协调对象，不依赖安装目录、工作目录或用户临时目录
    @param [in] create true允许首次建立控制目录，false仅查询已有对象
    @return NI_OK、NI_NOT_FOUND或错误；这不代表Manager或业务就绪
    */
    int32_t open(bool create = true);

    /** 读取当前完整运行状态；head未变时只做一次共享原子读取
    @param [out] runtime 成功写完整快照，失败保持
    @return NI_OK或读取/格式错误
    */
    int32_t query(NetSenderGatewayRuntime& runtime);

    /** 从同一完整快照校验固定业务许可并取得运行代；不重新绑定或刷新许可
    @param [in] pid,birth,epoch,ticket 公开连接接纳时保存的实际业务身份和许可，均非0
    @param [out] runtime 成功写入同一快照的运行状态，失败保持
    @return NI_OK许可仍有效（未必STARTED），NI_CANCELLED已解绑/代次或资格不符，或读取错误
    */
    int32_t queryBound(uint32_t pid, uint64_t birth, uint64_t epoch, uint64_t ticket,
        NetSenderGatewayRuntime& runtime);

    /** 低频回收确认死亡的业务/覆盖者，死亡Guard须等已登记Manager实际退出才释放
    @return NI_OK或错误；进程查询未知时保留，空业务集合本身不触发关闭
    */
    int32_t reconcile();

    /** 登记实际业务使用，调用方已经获得业务真实PID及完整创建身份
    @param [in] pid,birth 目标进程，必须经系统再次核实仍是同一实例
    @param [in] request 非空ASCII请求号，最多128字节；借用至返回
    @param [in] automatic 自动连接true，不得解除stop/detach/destroy留下的禁止记录
    @param [in] epoch 本次请求开始时捕获的固定代次，内部重试不更换
    @param [in] revision 同次query得到的m_revision，内部重试不更新
    @param [out] ticket 成功有效资格，失败保持；公开NetSender门面自行保存和查询，不暴露给业务
    @return NI_OK登记已提交；不等于本地STARTED或真实业务ready
    */
    int32_t bind(uint32_t pid, uint64_t birth, const char* request, bool automatic,
        uint64_t epoch, uint64_t revision, uint64_t& ticket);

    /** 在当前快照检查启动资格。常驻复用已有Guard时同时登记；需要创建进程时留待创建成功后登记。
    @param [in] pid,birth,request,automatic,epoch,revision 与bind相同
    @param [in] replace 是否要求启动新的覆盖进程
    @param [out] ticket 复用时返回已提交票据
    @param [out] runtime 成功复用时返回登记所在快照
    @return NI_OK已复用，NI_READY需要启动进程。无接管者的停机期间常驻请求返回NI_INVALID_STATE，可在旧Manager退出后重试。
    */
    int32_t prepareStart(uint32_t pid, uint64_t birth, const char* request, bool automatic,
        uint64_t epoch, uint64_t revision, bool replace, uint64_t& ticket, NetSenderGatewayRuntime& runtime);

    /** 查询同一实际业务的当前有效资格，不重新登记
    @param [in] pid,birth 完整业务身份
    @param [out] ticket 成功资格，其他情况保持
    @return NI_OK 表示有效，NI_NOT_FOUND 表示未绑定或确认已退出，无法核实身份或读取失败返回错误且保留输出
    */
    int32_t ticket(uint32_t pid, uint64_t birth, uint64_t& ticket);

    /** 提交本次业务解绑；最后有效stop在同一笔事务内决定关闭
    @param [in] pid,birth,ticket 当前业务完整身份和资格，旧资格不影响新登记
    @param [in] stop true应用最后使用者关闭规则，false只解绑
    @return NI_OK表示已提交或旧资格无效；需要关闭时仍由Guard协作收尾，不等待或强杀
    */
    int32_t release(uint32_t pid, uint64_t birth, uint64_t ticket, bool stop);

    /** 撤销本代全部业务与旧启动请求，要求Guard优雅关闭；不以超时强杀
    @return NI_OK仅表示请求已提交或已提交过，查询到实际进程均退出才是完成
    */
    int32_t destroy();

    /** 当前Guard尝试取得启动或覆盖资格，不在本方法创建Manager
    @param [in] replace true覆盖竞争，false常驻竞争；等待与Sleep(1)由Guard入口负责
    @param [in] epoch 该启动请求开始时捕获的固定代次
    @return NI_OK候选提交，NI_READY暂未取得，NI_CANCELLED旧请求失效，或错误；成功仍须query核对当前owner及阶段
    */
    int32_t claim(bool replace, uint64_t epoch);

    /** 取得启动资格并登记公开命令的确认责任，等待者不能确认别人的新代
    @param [in] replace,epoch 同claim两参数重载
    @param [in] commandPid,commandBirth 实际命令完整身份；均为0表示无需命令确认
    @return NI_OK、NI_READY、NI_CANCELLED或错误；不创建Manager
    */
    int32_t claim(bool replace, uint64_t epoch, uint32_t commandPid, uint64_t commandBirth);

    /** 按公开命令最初的观察竞争资格，常驻请求遇到后来启动过的代次即让出
    @param [in] replace,epoch,commandPid,commandBirth 同四参数重载
    @param [in] startRevision 请求初读的注册序号，UINT64_MAX表示由本次竞争首次读取
    @return NI_OK已取得，NI_READY竞争失败，NI_CANCELLED请求失效，或存储错误
    */
    int32_t claim(bool replace, uint64_t epoch, uint32_t commandPid, uint64_t commandBirth, uint64_t startRevision);

    /** 原公开命令确认同一快照中的STARTED，然后允许后续覆盖者接续
    @param [in] epoch,launch 命令已观察到的原请求隔离代次及Manager子代号
    @return NI_OK已确认；NI_CANCELLED身份、代次或阶段改变；其他为存储错误
    */
    int32_t acknowledge(uint64_t epoch, uint64_t launch);

    /** 当前Guard登记自己的实际子进程，再发布初始化许可
    @param [in] pid,birth 实际创建的Manager完整身份，调用方必须持有对应创建句柄/监视
    @param [in] launch 创建前已公布的当前子代号
    @return NI_OK或拒绝；拒绝时Manager应自行取消，不得继续初始化
    */
    int32_t grant(uint32_t pid, uint64_t birth, uint64_t launch);

    /** 当前Manager发布本地初始化已完成；不发布上游或业务TLS ready
    @param [in] launch 自己已经获得许可的子代号
    @return NI_OK或取消/身份错误
    */
    int32_t started(uint64_t launch);

    /** 当前Manager更新协议工作状态；只能在本代本地STARTED之后
    @param [in] launch 本代号
    @param [in] ready 协议2表示上游就绪，协议3表示本机接收入口就绪；业务收发仍须等待本会话握手
    @return NI_OK或取消/身份错误
    */
    int32_t ready(uint64_t launch, bool ready);

    /** 当前Guard请求自己这一代优雅退出，不影响已被其他Guard接管的新代
    @return NI_OK已提交，NI_CANCELLED本对象不是当前Guard，或存储错误
    */
    int32_t shutdown();

    /** 对已创建并受监视的子代执行失败收尾，保留业务登记。
    @param [in] failedLaunch 非零时须匹配本 Guard 当前子代号；0 执行整代关闭。
    @return NI_OK、NI_CANCELLED 或存储错误。
    */
    int32_t shutdown(uint64_t failedLaunch);

    /** 当前Guard确认自有Manager和辅助资源已经结束后，释放本代监督身份；覆盖候选可提前撤回自己的预留
    @return NI_OK或错误；自身进程实际退出仍由外部监视确认
    */
    int32_t finished();

    /** 当前Guard在Manager已被确认退出后开始同配置的新子代恢复
    @param [in] launch 已结束的当前子代号
    @return NI_OK、NI_CANCELLED已请求收尾，或错误；成功后才创建新Manager
    */
    int32_t restart(uint64_t launch);

    /** 当前Guard在创建子进程前保存完整配置，失败保留原配置
    @param [in] arguments UTF8非空参数数组，元素不含NUL，最多64项；借用至返回
    @param [in] count 参数数，0表示默认配置
    @return NI_OK或状态/参数错误；内容需先由Guard的配置解析器校验
    */
    int32_t configure(const char* const* arguments, uint32_t count);

    /** 在调用方模块逐项复制当前监督配置，避免跨CRT转移容器所有权
    @param [in] receive 每个参数同步回调一次；借用字符串只到回调返回，返回false立即停止
    @param [in] context 原样传回，生命周期覆盖本次调用
    @return NI_OK或读取/回调错误；不在回调中重入本实例
    */
    int32_t arguments(bool (*receive)(void* context, const char* argument), void* context);

    /** 判断完整进程实例是否仍存在，不把查询失败当成死亡
    @param [in] pid,birth 需核对的非空实际身份
    @return 1相同实例存活，0明确退出或PID已被另一身份复用，-1无法判断
    */
    static int32_t alive(uint32_t pid, uint64_t birth);

private:
    /** 将已成功读取的本对象快照复制成固定布局结果；不再次读取head
    @param [out] runtime 完整结果
    */
    void copyRuntime(NetSenderGatewayRuntime& runtime) const;

    /** 运行同一登记检查；reuse为空时直接提交，否则仅在已有常驻Guard可复用时提交。
    @param [in] pid,birth,request,automatic,epoch,revision,replace 本次业务资格和启动意图
    @param [out] ticket 成功登记的业务票据
    @param [out] reuse 可选的已提交快照
    @return 接纳、需要创建或错误状态
    */
    int32_t updateBinding(uint32_t pid, uint64_t birth, const char* request, bool automatic,
        uint64_t epoch, uint64_t revision, bool replace, uint64_t& ticket, NetSenderGatewayRuntime* reuse);

    /** 禁止复制内部映射所有权
    @param [in] other 原实例
    */
    NetSenderGatewaySupervisor(const NetSenderGatewaySupervisor& other);

    /** 禁止赋值内部映射所有权
    @param [in] other 原实例
    @return 不提供实现
    */
    NetSenderGatewaySupervisor& operator=(const NetSenderGatewaySupervisor& other);

private:
    // 仅由本库分配/释放的内部协调对象，避免STL所有权跨DLL
    void* m_context;
};
#endif