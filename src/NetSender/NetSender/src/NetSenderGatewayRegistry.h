#pragma once
#include "NetSenderGatewaySnapshot.h"
#include <stdint.h>
#include <string>
#include <vector>

// 整套客户端的本地生命周期；业务TLS就绪独立保存，不能用此阶段代替
enum NetSenderGatewayPhase : uint32_t
{
    // 没有本代Guard/Manager，可以申请启动
    NET_SENDER_GATEWAY_IDLE = 0,
    // 已取得启动资格，尚未完成本地入口初始化
    NET_SENDER_GATEWAY_STARTING = 1,
    // 本地初始化完成，Guard持续监督；上游可能尚未就绪
    NET_SENDER_GATEWAY_RUNNING = 2,
    // 已禁止新增启动，等待原Guard/Manager完成协作清理
    NET_SENDER_GATEWAY_STOPPING = 3
};

// 同机当前boot内的实际进程身份，不把PID存在或查询失败当成同一实例
struct NetSenderGatewayProcess
{
public:
    // 0表示空进程
    uint32_t m_pid;
    // 操作系统提供的完整创建身份，空进程时0
    uint64_t m_birth;

public:
    /** 初始化为空身份
    */
    NetSenderGatewayProcess();

    /** 比较完整进程实例，空身份也按字段比较
    @param [in] other 另一个同boot身份
    @return PID和完整创建身份均相同时true
    */
    bool equals(const NetSenderGatewayProcess& other) const;
};

// 每个业务进程仅一项；解绑后保留禁自动重启记录，直到证实该进程退出
struct NetSenderGatewayBinding
{
public:
    // 实际业务进程，不能使用短命Guard命令进程代替
    NetSenderGatewayProcess m_process;
    // 最近一次绑定的一次性资格，重新绑定递增
    uint64_t m_ticket;
    // 最近解绑时的单调序号；旧请求不能越过该栅栏重新绑定
    uint64_t m_releaseRevision;
    // 最近一次显式请求标识，用于同请求幂等及迟到拒绝
    std::string m_request;
    // true计入本次使用者，false为禁止旧自动重连的解绑记录
    bool m_bound;

public:
    /** 初始化无资格的解绑记录
    */
    NetSenderGatewayBinding();
};

// 一次head CAS提交的完整状态；不在多个原子字间拆开人数及停止决定
struct NetSenderGatewayRegistryState
{
public:
    // 本地生命周期阶段
    NetSenderGatewayPhase m_phase;
    // destroy和有效最后stop推进的启动请求隔离代次，初始1
    uint64_t m_epoch;
    // 已使用的资格/子代编号，永不回绕
    uint64_t m_serial;
    // 当前持有监督资格的Guard，未认领时为空
    NetSenderGatewayProcess m_guard;
    // 覆盖交接等待者；原Guard/Manager收尾后由它接续，常驻竞争者不能越过
    NetSenderGatewayProcess m_replacer;
    // 当前已登记但未必获准初始化的Manager
    NetSenderGatewayProcess m_manager;
    // 需要确认本次启动的短命公开命令身份；为空时无需确认，不计入业务人数。
    NetSenderGatewayProcess m_command;
    // 最近一次授予的子代号；空闲时内部保留，以区分业务登记冲突和已经完成的启动。
    uint64_t m_launch;
    // 已创建本代启动意图、尚未确认它完成或取消
    bool m_pendingLaunch;
    // 完整子进程身份已经提交并允许初始化
    bool m_granted;
    // Manager本地IPC入口已完成初始化
    bool m_started;
    // Manager协议工作状态：协议2为上游就绪，协议3为本机入口就绪；业务须等待自己的TLS会话
    bool m_ready;
    // 本次有效最后stop或destroy已经撤销启动请求；与覆盖交接的STOPPING分开
    bool m_revoked;
    // 当前监督代使用的完整Manager配置参数；Guard崩溃恢复仍沿用本配置
    std::vector<std::string> m_arguments;
    // 真实使用者及活进程的解绑记录，直到实际死亡才允许回收
    std::vector<NetSenderGatewayBinding> m_bindings;

public:
    /** 初始化尚无进程、epoch为1的完整状态
    */
    NetSenderGatewayRegistryState();

    /** 无分配交换完整状态，供失败不修改输出的提交边界使用
    @param [in,out] other 另一份完整状态
    */
    void swap(NetSenderGatewayRegistryState& other);
};

// NetSender与Guard共用的低频登记事务；各自对象归单一执行者，跨进程CAS无登记写锁
class NetSenderGatewayRegistry
{
public:
    /** 打开同一已建立的本boot目录
    @param [in] directory 完整路径，由上层固定角色与boot
    @param [in] create false不创建控制文件
    @return 目录与原子文件可用时true
    */
    bool open(const std::string& directory, bool create = true);

    /** 关闭本对象，不删除共享状态
    @return 本对象资源关闭成功时true
    */
    bool close();

    /** 只查询当前发布head，不读取正文
    @param [out] head 成功代次，失败保持
    @return 映射有效时true
    */
    bool head(uint64_t& head) const;

    /** 读取并严格解析完整登记，失败不改输出
    @param [out] head,state 稳定代次和完整状态
    @return 读取及所有格式检查均成功时true
    */
    bool read(uint64_t& head, NetSenderGatewayRegistryState& state) const;

    /** 编码并按原head提交；调用方必须在冲突后重新读取、重新计算
    @param [in] head,state read所得head及本次完整候选
    @param [out] published 成功新head，其他情况保持
    @return 1已提交，0竞争冲突，-1错误
    */
    int32_t publish(uint64_t head, const NetSenderGatewayRegistryState& state, uint64_t& published);

    /** 申请启动/覆盖资格，候选提交前不允许创建Manager
    @param [in,out] state 完整候选
    @param [in] owner 真实当前Guard的完整身份
    @param [in] replace true等待覆盖，false常驻竞争失败立即退出
    @param [in] epoch 启动请求捕获的固定代次，destroy之后不刷新
    @param [in] command 公开命令的完整身份；空身份表示内部SDK不要求命令回执
    @return 1候选改变，0未取得或仍在等原代收尾，-1请求失效；publish后检查guard是否等于owner再创建子进程
    */
    static int32_t claim(NetSenderGatewayRegistryState& state, const NetSenderGatewayProcess& owner,
        bool replace, uint64_t epoch, const NetSenderGatewayProcess& command = NetSenderGatewayProcess());

    /** 本次公开命令确认已观察到自己启动的本地实例，允许下一覆盖者接续
    @param [in,out] state 当前完整候选
    @param [in] command 原启动命令的完整身份，不允许其他进程代确认
    @param [in] epoch,launch 原请求隔离代次及已经观察的本地子代号
    @return 1清除待确认身份，-1未STARTED、身份/代次不符或已被撤销
    */
    static int32_t acknowledge(NetSenderGatewayRegistryState& state, const NetSenderGatewayProcess& command,
        uint64_t epoch, uint64_t launch);

    /** 登记已创建但尚未初始化的确切Manager，并发布本代许可
    @param [in,out] state 完整候选
    @param [in] owner,manager Guard及其实际子进程的完整身份，创建归属由上层核实
    @param [in] launch 创建前已提交的子代握手号
    @return 1候选改变，0已同样登记，-1本代已取消或不匹配
    */
    static int32_t grant(NetSenderGatewayRegistryState& state, const NetSenderGatewayProcess& owner,
        const NetSenderGatewayProcess& manager, uint64_t launch);

    /** Manager本地初始化完成后发布STARTED；若有公开命令确认责任，确认前继续保留启动资格
    @param [in,out] state 完整候选
    @param [in] manager 实际当前Manager完整身份
    @param [in] launch 已获准的同一子代
    @return 1候选改变，0已STARTED，-1取消或身份不符
    */
    static int32_t started(NetSenderGatewayRegistryState& state, const NetSenderGatewayProcess& manager,
        uint64_t launch);

    /** 原Guard确认自有Manager和辅助工作已实际结束后释放本代身份；覆盖候选只撤回自己的预留
    @param [in,out] state 完整候选
    @param [in] owner 本代Guard或覆盖候选完整身份
    @return 1候选改变，0不持有本代资格；外部仍须等Guard进程本身实际退出
    */
    static int32_t finished(NetSenderGatewayRegistryState& state, const NetSenderGatewayProcess& owner);

    /** 在本地候选上接纳业务登记，不启动进程；进程真实身份在调用前由上层验证
    @param [in,out] state 完整候选
    @param [in] process 有效完整身份
    @param [in] request 非空ASCII请求号，最多128字节
    @param [in] automatic true不解除已有解绑记录；显式START传false
    @param [in] epoch 原请求开始时固定的隔离代次，重试不得改成最新值
    @param [in] revision 请求开始时捕获的m_serial；CAS重试不刷新
    @param [out] ticket 成功资格，失败保持
    @return 1候选改变，0已有同进程资格，-1拒绝；只有后续publish成功才算接纳
    */
    static int32_t bind(NetSenderGatewayRegistryState& state, const NetSenderGatewayProcess& process,
        const std::string& request, bool automatic, uint64_t epoch, uint64_t revision, uint64_t& ticket);

    /** 在同一候选中撤销本次资格并立即决定是否关闭，重复或旧资格没有关闭意义
    @param [in,out] state 完整候选
    @param [in] process 实际业务完整身份
    @param [in] ticket 需要撤销的一次性资格
    @param [in] stop true只有有效撤销且当次无其他绑定才转STOPPING；false仅解绑
    @return 1候选改变，0旧/重复资格，-1代次耗尽；只有publish成功才生效
    */
    static int32_t release(NetSenderGatewayRegistryState& state, const NetSenderGatewayProcess& process,
        uint64_t ticket, bool stop);

    /** 撤销全部业务绑定并请求协作关闭，不等待、不强杀，每次成功均推进代次，撤销期间新到的请求
    @param [in,out] state 完整候选
    @return 1候选改变，-1代次耗尽；只有publish成功才生效
    */
    static int32_t destroy(NetSenderGatewayRegistryState& state);

private:
    /** 检查字段范围、生命周期约束和唯一业务PID，不修改状态
    @param [in] state 完整候选
    @return 格式可表示且约束一致时true
    */
    static bool valid(const NetSenderGatewayRegistryState& state);

    /** 将有效状态编码为确定的大端字段，失败不改输出
    @param [in] state 完整状态
    @param [out] bytes 成功替换完整格式字节
    @return 格式与范围合法时true
    */
    static bool encode(const NetSenderGatewayRegistryState& state, std::vector<uint8_t>& bytes);

    /** 严格解码全部字段，拒绝重复PID、截断、非法布尔、无效身份和尾部数据
    @param [in] bytes 完整不可变正文
    @param [out] state 成功替换，失败保持
    @return 格式及交叉字段有效时true
    */
    static bool decode(const std::vector<uint8_t>& bytes, NetSenderGatewayRegistryState& state);

    /** 追加完整64位大端字段，不依赖对齐或本机大小端
    @param [in,out] bytes 输出容器
    @param [in] value 完整数值
    */
    static void append(std::vector<uint8_t>& bytes, uint64_t value);

    /** 有界读取完整字段，失败不推进位置或修改值
    @param [in] bytes 完整输入
    @param [in,out] position 当前字节位置
    @param [out] value 成功完整64位值
    @return 剩余至少8字节时true
    */
    static bool take(const std::vector<uint8_t>& bytes, size_t& position, uint64_t& value);

private:
    // 当前对象拥有的共享映射，数据由单head提交
    NetSenderGatewaySnapshot m_snapshot;
};