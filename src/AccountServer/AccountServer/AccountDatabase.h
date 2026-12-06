#pragma once
#include "AccountDatabaseTypes.h"
#include "AccountSql.h"
#include <map>

// 一个工作执行者拥有一个连接；不在网络/GUI线程运行KDF或等待数据库。
class AccountDatabase
{
  public:
    /** 打开独立账号库，校验MySQL账号库身份/schema，仅InnoDB事务提交后成功；错误由status返回
    @param [in] path UTF8绝对MySQL配置INI路径，不接受SQLite文件
    @param [in] mathEnabled 是否允许本轮数学题充值
    */
    AccountDatabase(const std::string& path, bool mathEnabled);

    /** 回滚未完成事务并关闭连接
    */
    ~AccountDatabase();

    /** 注册密码账号并替换本设备类别会话；login为空时生成账号
    @param [in] login 3至64字节合法UTF8账号，可空；ASCII大小写归一，不接纳控制字符
    @param [in] password 新密码8至128字节，不接受控制字符
    @param [in] origin 网关根来源
    @param [in] product 独立产品ID
    @param [in] utc 服务端UTC秒，不能使用客户端值
    @return 已提交的新身份及一次返回的token
    */
    AccountIdentity registerPassword(const std::string& login, const std::string& password, const NetInterfaceOrigin& origin,
                                     uint32_t product, int64_t utc);

    /** 验证密码后原子替换同电脑/手机名额，成功升级旧Cook密码成本
    @param [in] login 账号
    @param [in] password 密码
    @param [in] origin 根来源
    @param [in] product 产品
    @param [in] utc 服务端时间
    @return 提交成功后的身份
    */
    AccountIdentity loginPassword(const std::string& login, const std::string& password, const NetInterfaceOrigin& origin, uint32_t product,
                                  int64_t utc);

    /** 每次敏感操作重新验证在线会话及服务端到期时间
    @param [in] token 令牌
    @param [in] origin 根来源
    @param [in] product 产品
    @param [in] utc 服务端时间
    @param [in] requireVip 是否必须有有效VIP
    @return 不包含原token的身份
    */
    AccountIdentity state(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc,
                          bool requireVip = false);

    /** 旋转本名额令牌，旧token在提交后立即失效
    @param [in] token 当前令牌
    @param [in] origin 根来源
    @param [in] product 产品
    @param [in] utc 服务端时间
    @return 新令牌及身份
    */
    AccountIdentity refresh(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc);

    /** 撤销当前令牌；已撤销可安全重试，不影响后来新会话
    @param [in] token 旧令牌
    @param [in] origin 根来源
    @param [in] product 可信原请求产品，不能用其他产品令牌退出
    @param [in] utc 服务端时间
    @return 已提交撤销的旧身份；已失效旧令牌幂等返回空身份
    */
    AccountIdentity logout(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc);

    /** 同用户/产品/幂等键只创建一个订单，固定180秒快照
    @param [in] token 有效令牌
    @param [in] origin 来源
    @param [in] product 产品
    @param [in] key 客户端32字符随机幂等键，仅标识重试不构成授权
    @param [in] utc 服务端时间
    @return 新或已有订单，绝不返回答案
    */
    AccountMathOrder createMathOrder(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, const std::string& key,
                                     int64_t utc);

    /** 查询本人本产品订单，过期状态按服务器更新
    @param [in] token 令牌
    @param [in] origin 来源
    @param [in] product 产品
    @param [in] order 订单ID
    @param [in] utc 服务端时间
    @return 订单状态
    */
    AccountMathOrder queryOrder(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, const std::string& order,
                                int64_t utc);

    /** 每单最多更换5次题目，旧题号立即失效，不延长订单期限
    @param [in] token 令牌
    @param [in] origin 来源
    @param [in] product 产品
    @param [in] order 订单ID
    @param [in] utc 服务端时间
    @return 新题目
    */
    AccountMathOrder refreshQuestion(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, const std::string& order,
                                     int64_t utc);

    /** 固定5次答题预算；成功在同一事务写确认、订单和权益，已成功原结果幂等返回
    @param [in] token 令牌
    @param [in] origin 来源
    @param [in] product 产品
    @param [in] order 订单ID
    @param [in] question 当前题号
    @param [in] answer 用户整数答案，不执行表达式
    @param [in] utc 服务端时间
    @return 提交成功的履约结果
    */
    AccountMathOrder answerQuestion(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, const std::string& order,
                                    const std::string& question, int32_t answer, int64_t utc);

    /** 本人取消未履约订单，已成功订单不能回滚或重复发放
    @param [in] token 令牌
    @param [in] origin 来源
    @param [in] product 产品
    @param [in] order 订单ID
    @param [in] utc 服务端时间
    @return 订单终态
    */
    AccountMathOrder cancelOrder(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, const std::string& order,
                                 int64_t utc);

    /** 最近一次操作或初始化的明确结果
    @return AccountResult
    */
    int32_t status() const;

    /** 短事务预留限额，事务外发送，成功且重新核验后激活挑战；失败预留仍计数，不返回答案
    @param [in] phone 规范E164手机号
    @param [in] purpose 1登录、2绑定、3修改密码
    @param [in] token 绑定时有效令牌
    @param [in] origin 可信来源
    @param [in] product 产品
    @param [in] utc 服务端时间
    @param [in] provider 已配置服务端发送器
    @param [in,out] permit 服务入口已取得的共享渠道许可，独占发送器可省略
    @return 成功32字符挑战号，否则空；status说明结果
    */
    std::string sendSms(const std::string& phone, uint32_t purpose, const std::string& token, const NetInterfaceOrigin& origin,
                        uint32_t product, int64_t utc, const AccountProviderOptions& provider, AccountProviderPermit* permit = nullptr);

    /** 验证一次手机挑战，自动建账号或绑定当前账号，事务内消费挑战
    @param [in] challenge 服务端发放号
    @param [in] code 6位数字
    @param [in] token 绑定时有效令牌
    @param [in] bind 是否绑定
    @param [in] origin 可信来源
    @param [in] product 产品
    @param [in] utc 服务器时间
    @return 已提交身份，登录才带新token
    */
    AccountIdentity verifySms(const std::string& challenge, const std::string& code, const std::string& token, bool bind,
                              const NetInterfaceOrigin& origin, uint32_t product, int64_t utc);

    /** 独立验证用途3的短信，消费验证码并返回有效300秒的一次性改密凭据
    @param [in] challenge 改密短信挑战号
    @param [in] code 六位短信验证码
    @param [in] origin 网关可信设备来源
    @param [in] product 产品编号
    @param [in] utc 服务端时间
    @return 成功64位随机凭据，失败空；数据库仅保存摘要
    */
    std::string verifyPasswordSms(const std::string& challenge, const std::string& code, const NetInterfaceOrigin& origin,
                                  uint32_t product, int64_t utc);

    /** 通过已验证凭据设置全新密码并撤销该账号全部会话及改密凭据
    @param [in] proof 上一步一次性凭据
    @param [in] password 新密码8至128字节，无控制字符
    @param [in] origin 同一设备类别和设备
    @param [in] product 同一产品
    @param [in] utc 服务端时间
    @return 成功提交后的用户UID；失败为空，仅供服务宿主生成账户级撤权效果
    */
    std::string resetPassword(const std::string& proof, const std::string& password, const NetInterfaceOrigin& origin,
                       uint32_t product, int64_t utc);

    /** 官方提供商校验通过后登录，已验证Union身份用于小程序/App共用账号
    @param [in] external 回调提供的命名空间与身份
    @param [in] origin 来源
    @param [in] product 产品
    @param [in] utc 时间
    @return 已提交身份
    */
    AccountIdentity loginExternal(const AccountProviderIdentity& external, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc);

    /** 仅当前执行者设置提交前取消回调；本次执行后必须清空
    @param [in] cancellation 可空、短且不抛异常
    @param [in] context 本次调用借用上下文
    */
    void setCancellation(AccountCancellation cancellation, void* context);

    /** 标注当前公开命令，仅用于不含参数的存储诊断
    @param [in] operation 账号命令编号
    */
    void setOperation(uint32_t operation);

  public:
    /** 设置产品演示渠道覆盖；全局关闭时不能被产品开关重新启用
    @param [in] product 正产品号
    @param [in] enabled 是否允许该产品演示订单
    @return AccountResult
    */
    int32_t setMathEnabled(uint32_t product, bool enabled);

    /** 查询全局与本产品策略合成后的演示渠道状态
    @param [in] product 产品号
    @return 是否启用
    */
    bool mathEnabled(uint32_t product) const;

    /** 服务宿主使用实时UTC，直接数据库回归仍可传入可控时间
    @param [in] enabled 是否在获取事务锁后重新读取服务端UTC
    */
    void setRealtimeClock(bool enabled);

  private:
    /** 开始独立操作，初始化失败时保持拒绝
    */
    void beginOperation();

    /** 恢复必要会话设置及持久性校验
    @param [in] startup 仅首次允许沿用原安装的持久性设置修正
    */
    void configureConnection(bool startup);

    /** 无事务及语句借用时至多重建一次；不等待退避、不建库或迁移、不重放原业务
    */
    void recoverConnection();

    /** 在返回前检查事务结果；失败清除全部身份与token
    @param [in] value 内部候选结果
    @return 带明确结果的身份
    */
    AccountIdentity finishIdentity(const AccountIdentity& value) const;

    /** 失败清除订单数据，不能把部分履约作为成功输出
    @param [in] value 内部候选订单
    @return 带明确结果的订单
    */
    AccountMathOrder finishOrder(const AccountMathOrder& value) const;

    /** 创建/核验数据库schema，版本不能静默降级
    */
    void initialize();

    /** 在停旧服务且持有schema命名锁时，将旧共享槽按已存在令牌的产品拆分，可在DDL中断后继续
    */
    void upgradeProductSessions();

    /** 校验并持久保存UTC高水位，回拨时拒绝权益授权
    @param [in] utc 可信服务器时间
    */
    void checkClock(int64_t& utc);

    /** 当前事务内验证令牌/设备类别/到期并读取本产品权益
    @param [in] token 令牌
    @param [in] origin 来源
    @param [in] product 产品
    @param [in] utc 当前时间
    @return 无原token的身份
    */
    AccountIdentity identity(const std::string& token, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc);

    /** 从同一数据库快照读取会话和权益，无匹配身份时返回空结果，SQL错误记录在连接上下文
    @param [in] token 已校验格式的令牌
    @param [in] origin 可信来源
    @param [in] product 产品标识
    @param [in] utc 查询时刻
    @param [in] deviceSlot 已校验的设备槽
    @param [in] currentSecond 是否要求数据库已提交的时间恰好等于查询时刻
    @return 当前产品和设备的身份
    */
    AccountIdentity lookupIdentity(const std::string& token, const NetInterfaceOrigin& origin,
        uint32_t product, int64_t utc, int32_t deviceSlot, bool currentSecond);

    /** 当前事务内原子替换一个名额并返回新token
    @param [in] user 账号ID
    @param [in] origin 来源
    @param [in] product 产品
    @param [in] utc 时间
    @return 新会话
    */
    AccountIdentity issueSession(const std::string& user, const NetInterfaceOrigin& origin, uint32_t product, int64_t utc);

    /** 当前事务内按所有者和产品加载订单；不泄漏他人订单是否存在
    @param [in] user 用户
    @param [in] product 产品
    @param [in] order 订单ID
    @param [in] utc 时间
    @return 展示安全的订单
    */
    AccountMathOrder order(const std::string& user, uint32_t product, const std::string& order, int64_t utc);

    /** 当前写事务内验证渠道快照并仅履约一次；未来验签支付走同一入口
    @param [in] order 已验证归属的订单
    @param [in] confirmation 只允许服务端已验证的渠道确认
    @param [in] utc 服务器时间
    */
    void fulfill(const AccountMathOrder& order, const AccountVerifiedConfirmation& confirmation, int64_t utc);

    /** 创建简单整数题，不解析任何客户端表达式
    @param [out] text 显示题目
    @param [out] answer 服务端答案
    */
    void question(std::string& text, int32_t& answer);

    /** 检查产品编号
    @param [in] product 四个已配置产品之一
    */
    void checkProduct(uint32_t product);

    /** 校验来源并映射电脑/手机名额，Wx和App同为2
    @param [in] origin 网关附加来源
    @return 1电脑或2手机
    */
    int32_t slot(const NetInterfaceOrigin& origin);

    /** 设备声明的稳定字节编码；不能单独用作登录凭据
    @param [in] origin 已验证格式的来源
    @return 32字符
    */
    static std::string device(const NetInterfaceOrigin& origin);

    /** 统一ASCII账号大小写，拒绝未知字符和空值
    @param [in] login 用户名
    @return 规范用户名
    */
    std::string normalizeLogin(const std::string& login);

    /** 事务外生成自动账号及密码摘要，及时检查取消
    @return 不含密码明文的候选
    */
    AccountAutomaticUser prepareAutomaticUser();

    /** 事务内插入已准备候选，调用者须重查手机/第三方唯一身份
    @param [in] candidate 事务外准备的候选
    @param [in] phone 规范号码或空
    @param [in] utc 时间
    @return 已创建用户号，失败空
    */
    std::string createAutomaticUser(const AccountAutomaticUser& candidate, const std::string& phone, int64_t utc);

    /** 调用昂贵运算或外部提供商前后检查本请求取消，回调必须短且不抛异常
    */
    void checkCancellation();

    /** 不可复制连接
    @param [in] other 独占对象
    */
    AccountDatabase(const AccountDatabase& other);

    /** 不可赋值
    @param [in] other 独占对象
    @return 不可调用
    */
    AccountDatabase& operator=(const AccountDatabase& other);

  private:
    AccountSqlContext m_database;
    int32_t m_initialResult;
    // 冻结的原地址、账号和库名；驱动切换事务不得改变这份配置
    MysqlCppConfig m_connectionOptions;
    // steady_clock毫秒，下次允许尝试时间；不在worker中sleep
    uint64_t m_nextRecovery;
    // 每个连接独立250至2000毫秒退避
    uint32_t m_recoveryDelay;
    bool m_mathEnabled;
    // 在线服务按实时时钟校验，直接数据库用例保留可控时钟
    bool m_realtimeClock;
    // 仅在当前连接使用已提交的一致读时采用单语句状态查询。
    bool m_snapshotReads;
    // 最多64项产品覆盖；全局关闭优先
    std::map<uint32_t, bool> m_mathProducts;
};