#pragma once
#include "../../NetGatewayTest/NetGatewayTest/NetTestProcess.h"
#include "CSystem/CSystemAPI.h"
#include <memory>
#include <string>
#include <vector>

// 测试先于生产接口建立；旧SDK没有实际方法时明确失败，不模拟原子结果
class NetClientAtomicAccess
{
public:
    /** 调用实际系统启动身份查询，旧SDK缺少接口时失败
    @param [out] identity 系统原始启动身份
    @param [in] selected 编译期选择
    @return 实际查询结果
    */
    template<class System>
    static auto boot(std::string& identity, int selected) -> decltype(System::systemBootIdentity(identity));

    /** 缺少实际接口时明确失败，不用每次随机数模拟系统身份
    @param [out] identity 失败清空
    @param [in] selected 编译期选择
    @return false
    */
    template<class System>
    static bool boot(std::string& identity, long selected);

    /** 打开同一后备文件，不改变已存在的原子字
    @param [in,out] path,words,state 文件路径、原子字数量及空输出状态
    @param [in] selected 编译期重载选择
    @return 实际接口结果；无接口不能视为通过
    */
    template<class System>
    static auto open(const std::string& path, uint32_t words, std::vector<uint64_t>& state, int selected) -> decltype(System::openSharedAtomicFile(path, words, state));

    /** 打开同一后备文件，不改变已存在的原子字；缺少接口时返回失败
    @param [in,out] path,words,state 文件路径、原子字数量及空输出状态
    @param [in] selected 编译期重载选择
    @return 实际接口结果；无接口不能视为通过
    */
    template<class System>
    static auto open(const std::string& path, uint32_t words, std::vector<uint64_t>& state, long selected) -> bool;

    /** 读取实际映射的一个原子字
    @param [in,out] state,index,value 映射、字下标及输出
    @param [in] selected 编译期重载选择
    @return 实际接口结果；无接口不能视为通过
    */
    template<class System>
    static auto read(const std::vector<uint64_t>& state, uint32_t index, uint64_t& value, int selected) -> decltype(System::readSharedAtomicFile(state, index, value));

    /** 读取实际映射的一个原子字；缺少接口时返回失败
    @param [in,out] state,index,value 映射、字下标及输出
    @param [in] selected 编译期重载选择
    @return 实际接口结果；无接口不能视为通过
    */
    template<class System>
    static auto read(const std::vector<uint64_t>& state, uint32_t index, uint64_t& value, long selected) -> bool;

    /** 调用实际跨进程CAS
    @param [in,out] state,index,expected,desired 映射、下标、比较值及新值
    @param [in] selected 编译期重载选择
    @return 实际接口结果；无接口不能视为通过
    */
    template<class System>
    static auto exchange(const std::vector<uint64_t>& state, uint32_t index, uint64_t& expected, uint64_t desired, int selected) -> decltype(System::compareExchangeSharedAtomicFile(state, index, expected, desired));

    /** 调用实际跨进程CAS；缺少接口时返回失败
    @param [in,out] state,index,expected,desired 映射、下标、比较值及新值
    @param [in] selected 编译期重载选择
    @return 实际接口结果；无接口不能视为通过
    */
    template<class System>
    static auto exchange(const std::vector<uint64_t>& state, uint32_t index, uint64_t& expected, uint64_t desired, long selected) -> int32_t;

    /** 关闭本进程映射，不删除或重置后备对象
    @param [in,out] state 本进程唯一拥有的映射状态
    @param [in] selected 编译期重载选择
    @return 实际接口结果；无接口不能视为通过
    */
    template<class System>
    static auto close(std::vector<uint64_t>& state, int selected) -> decltype(System::closeSharedAtomicFile(state));

    /** 关闭本进程映射，不删除或重置后备对象；缺少接口时返回失败
    @param [in,out] state 本进程唯一拥有的映射状态
    @param [in] selected 编译期重载选择
    @return 实际接口结果；无接口不能视为通过
    */
    template<class System>
    static auto close(std::vector<uint64_t>& state, long selected) -> bool;

};

// 真实跨进程映射用例；拥有隔离目录及子进程，正常判定后才做兜底清理
class NetClientControlAtomicTest
{
public:
    /** 初始化未取得资源的测试上下文 */
    NetClientControlAtomicTest();

    /** 只清理本轮创建的进程、映射、文件及目录 */
    ~NetClientControlAtomicTest();

    /** 验证两份映射的完整64位CAS、失败回写、旧值释放和重新打开
    @return 实际原子值及不撤名语义均符合预期时0
    */
    static int basic();

    /** 三个真实进程同时竞争并累加，要求总数精确且进程均正常结束
    @return 全部跨进程CAS结果正确时0
    */
    static int contention();

    /** 在真实子进程分阶段写入正文后发布，父进程不得观察到半份发布
    @return 发布前后各原子字符合独立预期时0
    */
    static int publication();

    /** 三个进程同时创建尚不存在的文件并保留全部写入；现存零长度对象全部拒绝且不修改
    @return 并发创建及损坏对象拒绝均正确时0
    */
    static int creation();

    /** Windows发布句柄尚持DELETE访问时打开完整原子文件，短暂冲突须恢复，持续冲突须有界失败
    @return 真实共享模式、完整64位内容、拒绝删除与失败后空状态均正确时0
    */
    static int publicationSharing();


    /** 非法尺寸、错误现存尺寸、重复打开和越界访问均拒绝并保留有效映射
    @return 输入和失败后置条件均正确时0
    */
    static int rejection();

    /** 当前进程与真实子进程经公开Supervisor接口完成登记/许可/就绪/退出
    @return 所有实际身份、阶段、配置复制及退出后置条件正确时0
    */
    static int supervisor();

    /** 真实Guard监督器创建并授权实际Manager，destroy后两者正常退出
    @return 单实例、完整身份、正常收尾和实际进程树排空均正确时0
    */
    static int guardAuthorization();

    /** Manager实际运行错误退出后，Guard等待实际退出并按同配置恢复
    @return 新子代完整身份变化、旧代已退出且仍可正常关闭时0
    */
    static int guardRecovery();

    /** 两个真实Guard覆盖交接，新Manager只在旧Manager实际退出后启动
    @return 新Guard/Manager身份、原业务资格及正常收尾均正确时0
    */
    static int guardReplacement();

    /** Manager经正常停止文件退出0，Guard不再恢复
    @return 真实退出与空闲状态正确且观察窗口内无新进程时0
    */
    static int guardNormalExit();

    /** 测试可执行程序中的真实Guard或Manager分派，不替换生产监督结果
    @param [in] guard true进入Guard监督，false进入Manager
    @param [in] arguments 本角色原始参数；Guard参数为测试根目录和固定epoch
    @return 真实生产生命周期的退出码
    */
    static int supervisorProcessEntry(bool guard, const std::vector<std::string>& arguments);

    /** 真实Manager子进程必须先获Guard许可，完成本地初始化后响应destroy并正常退出
    @return 授权前无IPC、本地STARTED、真实退出及共享状态收尾均正确时0
    */
    static int managerAuthorization();

    /** 由父测试通过真实Supervisor授权独立Manager宿主，保留原场景和退出码
    @param [in] arguments 测试宿主参数，不含程序名及--fixture-manager
    @param [out] output 子进程完整输出
    @return 实际子进程退出码；授权、观察或清理失败返回1
    */
    static int runManagerFixture(const std::vector<std::string>& arguments, std::string& output);

    /** 实际Manager测试入口，仅将协调落点设为父测试目录
    @param [in] directory 父测试独占目录
    @param [in] guardPid,guardBirth,launch 固定启动许可参数
    @return 实际Manager初始化、run和uninit所得退出码
    */
    static int managerAuthorizationChild(const std::string& directory, const std::string& guardPid,
        const std::string& guardBirth, const std::string& launch);

    /** 核对Manager内部许可参数的完整十进制身份及失败输出保持
    @return 缺失、重复、溢出、前缀解析及跨代拒绝均正确时0
    */
    static int grantArguments();

    /** 实际单快照绑定查询：解绑、重绑、destroy不能让旧请求取得新运行代
    @return 当前许可有效且所有旧许可取消时0，失败时输出必须保持
    */
    static int bindingObservation();
    
    /** 手工Guard命令在真实回执前暂停，不应新增业务资格或阻止最后STOP
    @return 实际共享状态、正常命令退出与所有子树清理均符合预期时0
    */
    static int manualGuardRegistration();

    /** 复用STARTING实例时原Guard实际退出，公开业务启动命令必须报告失败而非永久等待
    @return 完整身份失效后命令及时返回非零，且共享状态和自有进程已清理时0
    */
    static int guardDeathDuringCommand();

    /** 旧Guard实际退出但同代替换者仍持有资格时，等待命令必须继续等候，destroy后才取消
    @return 公开命令在交接窗口仍活动且撤销后正常返回失败时0
    */
    static int guardReplacementDuringCommand();

    /** 在独占控制根运行死亡观察及真实替换资格窗口
    @param [in] replacement 是否由本测试身份取得同代替换资格
    @return 固定预期及所有自有进程、映射清理均正确时0
    */
    static int guardDeathScenario(bool replacement);


    /** 测试独占根中的Guard身份拥有者或公开业务启动命令
    @param [in] root,role 绝对隔离根及owner、owner-replacement、manager或waiter
    @param [in] business,birth 父测试完整业务身份的十进制文本
    @return owner按门退出0；waiter返回实际生产命令结果；参数错误2
    */
    static int guardDeathChild(const std::string& root, const std::string& role,
        const std::string& business, const std::string& birth);

    /** 在父测试独占目录运行当前正式手工命令，并在回执前交给共享同步门
    @param [in] root,path 父测试的控制根和已创建观察文件
    @return 命令及共享映射清理成功0，否则非零
    */
    static int manualGuardCommandChild(const std::string& root, const std::string& path);

    /** A的STOP事务已发布但未返回时，B执行DETACH到零，不得让A改变原关闭决定
    @return 真实Guard和Manager持续运行、命令返回正常且最终destroy完整清理时0
    */
    static int stopCommitThenDetach();

    /** 在测试独占根执行实际STOP命令或保留独立业务身份，所有同步仅位于测试工程
    @param [in] root,role 绝对隔离根；role为business或stop
    @param [in] business,birth,ticket STOP目标完整业务身份及资格十进制文本
    @return 业务按门退出0；STOP返回实际命令结果；参数错误2
    */
    static int stopCommitChild(const std::string& root, const std::string& role,
        const std::string& business, const std::string& birth, const std::string& ticket);

    /** 通过CSystem实际启动/监视/回收直接子进程，核对参数和真实退出码
    @return 门控启动、非阻塞查询、重复查询、释放及失败输出全部正确时0
    */
    static int ownedChild();

    /** 真实子进程验证UTF8参数并等待共享原子门，返回独立退出码
    @param [in] path 父测试唯一拥有的控制文件
    @param [in] text 含空格、引号、反斜杠及中文的原始参数
    @return 完整门控成功37，参数或读取失败2，等待超时1
    */
    static int ownedChildEntry(const std::string& path, const std::string& text);
    
    /** 独立子进程检查Windows作业继承边界；仅子进程给自身配置测试作业
    @param [in] mode plain、allow、deny、nested或probe
    @param [in] job probe查询的本测试命名作业；空则查询任何作业
    @return 独立边界符合预期0，probe独立37/仍属于作业64，其他失败1
    */
    static int jobChildEntry(const std::string& mode, const std::string& job = std::string());

    /** 本测试实际子进程等待自己的许可后发布STARTED/ready，收到关闭后撤销ready并退出
    @param [in] directory 父测试的独占根目录，不是正式系统公共目录
    @return 全部步骤正常完成0，参数错2，其他失败1
    */
    static int supervisorChild(const std::string& directory);

    /** 两份真实存储竞争启动、覆盖交接及destroy撤销PendingLaunch
    @return 仅单一候选提交，子代许可及阶段边界均符合独立预期时0
    */
    static int registryStartup();

    /** 启动确认属于固定命令身份；其他覆盖者等确认，destroy及旧代确认不能解开新代
    @return 持久化、拒绝分支、确认后接续和退出清理均正确时0
    */
    static int registryStartupAcknowledgement();

    /** 实际登记存储验证stop/detach顺序、旧资格、自动重启禁止及destroy代次
    @return 所有完整候选及真实提交结果符合独立预期时0
    */
    static int registrySemantics();

    /** 实际快照存储中发布损坏登记格式，不得覆盖调用者输出
    @return 错误布尔、重复PID、截断及尾数据均拒绝时0
    */
    static int registryFormat();

    /** 父进程两次和三个独立子进程查询同一OS启动身份
    @return 全部32字节小写十六进制非零身份严格相同时0；不替代冷重启/休眠测试
    */
    static int bootIdentity();

    /** 两份存储读写、冲突保持、完整字节序及关闭重开
    @return 所有公开后置条件均满足时0
    */
    static int snapshotBasic();

    /** 当前快照缺失、截断、伪造代次必须失败且不能重置共享head
    @return 三种故障均被拒绝且恢复后可读时0
    */
    static int snapshotCorruption();

    /** 三个真实进程通过事务竞争累加完整正文，恰好提交300次
    @return 无丢更新且子进程全部正常结束时0
    */
    static int snapshotContention();

    /** 实际子进程只在测试独占目录内提交快照事务
    @param [in] directory 父测试拥有的绝对目录
    @param [in] actor 0至2
    @return 100次完整提交后0，失败1
    */
    static int snapshotChild(const std::string& directory, uint32_t actor);

    /** 只对父测试指定的隔离文件执行真实原子操作
    @param [in] path 父测试已创建目录中的后备文件绝对路径
    @param [in] mode add、publish、open或reject
    @param [in] actor 范围0至2，用于独立发布槽
    @return 正常完成0，失败或保护超时1，参数错误2
    */
    static int child(const std::string& path, const std::string& mode, uint32_t actor);

private:
    /** 共用真实Guard进程夹具，分别执行生命周期边界
    @param [in] scenario 0关闭、1错误恢复、2覆盖交接、3正常退出、4手工命令不占业务资格、5已提交STOP与DETACH交错
    @return 全部独立后置条件满足时0
    */
    static int supervisorScenario(uint32_t scenario);

    /** 创建本轮独占目录，不打开映射
    @return 目录已独占取得时true
    */
    bool prepare();

    /** 启动一个子进程并保留其完整所有权
    @param [in] mode 子进程动作
    @param [in] actor 0至2
    @return 启动成功时true
    */
    bool start(const std::string& mode, uint32_t actor);

    /** 等待全部实际子进程正常退出及其进程树排空
    @return 全部退出0且无后代时true
    */
    bool finished();

    /** 等待一个原子字等于独立预期，最多五秒
    @param [in] state 本进程有效映射
    @param [in] index 原子字下标
    @param [in] value 预期完整64位值
    @return 期限内观察到实际值时true
    */
    static bool waitValue(const std::vector<uint64_t>& state, uint32_t index, uint64_t value);

    /** 正常完成后回收映射及自有文件；失败也保留兜底清理责任
    @return 进程、映射和全部自有文件均已回收时true
    */
    bool cleanup();

    /** 禁止复制唯一拥有者
    @param [in] other 原上下文
    */
    NetClientControlAtomicTest(const NetClientControlAtomicTest& other);

    /** 禁止转移唯一拥有者
    @param [in] other 原上下文
    @return 不提供赋值实现
    */
    NetClientControlAtomicTest& operator=(const NetClientControlAtomicTest& other);

private:
    // CSystem直接子进程的唯一监视；确认退出前不删除共享后备文件
    uint64_t m_ownedMonitor;
    // 仅由本测试实际创建的直接子PID，POSIX未wait前不会被系统复用
    uint32_t m_ownedPid;
    // 本轮排他创建的绝对目录，未创建时为空
    std::string m_directory;
    // 本轮固定后备文件路径
    std::string m_path;
    // 当前进程的映射句柄状态
    std::vector<uint64_t> m_state;
    // 本轮实际子进程，直到收尾完成仍保留所有权
    std::vector<std::unique_ptr<NetTestProcess>> m_children;
    // 本轮拥有的日志、屏障和别名文件路径，清理不遍历其他目录
    std::vector<std::string> m_logs;
};
#include "NetClientControlAtomicTest.inl"