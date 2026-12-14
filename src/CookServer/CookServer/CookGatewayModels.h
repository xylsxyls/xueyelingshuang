#pragma once
#include "CorrespondParam/CorrespondParamAPI.h"
#include "NetSender/NetSenderAPI.h"
#include "HttpService/HttpServiceAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include <array>
#include <string>
#include <vector>

/** 在线账户分类，与Cook业务管理员角色分开 */
enum CookUserCategory
{
    // 尚未取得AccountServer当前连接的有效证明，禁止当作已登录
    COOK_USER_INVALID = 0,
    // AccountServer已经认证，本产品当前没有有效VIP
    COOK_USER_NORMAL = 1,
    // AccountServer已经认证且本产品VIP尚未到期
    COOK_USER_VIP = 2
};

/** Cook网关业务命令和protobuf字段，不重新实现网络协议 */
enum CookGatewayProtocol
{
    // 原Cook路由的有界请求；认证由内部Account子请求完成
    COOK_GATEWAY_REQUEST = 61000,
    // 媒体预检，仅返回原业务头及小型生成图片，不读取完整视频
    COOK_GATEWAY_FILE_INFO = 61001,
    // GET或POST
    COOK_GATEWAY_METHOD = 51000,
    // 服务内部路由，不能是外部URL或文件路径
    COOK_GATEWAY_URI = 51001,
    // 白名单业务头的JSON
    COOK_GATEWAY_HEADERS = 51002,
    // JSON或二进制业务体
    COOK_GATEWAY_BODY = 51003,
    // 保留原接口的状态码，传输成功不代表业务成功
    COOK_GATEWAY_STATUS = 51004,
    // 响应内容类型
    COOK_GATEWAY_CONTENT_TYPE = 51005,
    // 本次AccountServer认证结果，客户端交共享SDK校验
    COOK_GATEWAY_ACCOUNT_PROOF = 51006,
    // 首次注册的展示昵称，不参与账号认证
    COOK_GATEWAY_NICKNAME = 51007
};

/** 已核实的AccountServer身份，不接受客户端指定普通/VIP类别 */
struct CookGatewayIdentity
{
    /** 初始化为非法用户，未认证字段为空 */
    CookGatewayIdentity();
    // 仅由Account证明中的产品号填写
    uint32_t m_product;
    // 统一账号稳定ID，迁移时保留Cook原用户ID
    std::string m_userId;
    // 统一登录名
    std::string m_login;
    // 会话代次，文件授权撤销分组使用其字节
    std::string m_generation;
    // 服务端UTC秒
    int64_t m_serverUtc;
    // 本次证明的会话到期时间，文件授权不能超过它
    int64_t m_sessionExpires;
    // 本产品VIP到期UTC秒
    int64_t m_vipUntil;
    // 预留VIP等级
    int32_t m_vipLevel;
    // 非法/普通/VIP；由服务端时间和权益得出
    CookUserCategory m_category;
};

/** 一个根请求的独占状态，网络执行者关联Account子请求 */
struct CookGatewayCall
{
    /** 创建待认证请求
    @param [in] frame 已认证网关传入的根请求
    @param [in] origin 网关附加来源
    @param [in] nowMs 单调毫秒
    @param [in] rpc 已校验的信封
    */
    CookGatewayCall(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin, uint64_t nowMs, const NetInterfaceRpcView& rpc);
    /** 清除请求中的凭据和服务端证明 */
    ~CookGatewayCall();
    // 根路由号
    uint64_t m_root;
    // 原命令
    uint32_t m_type;
    // 所属网络服务代次
    uint64_t m_epoch;
    // 总截止时间
    uint64_t m_deadline;
    // 本进程接纳时的单调毫秒，区分账号核验/排队和业务执行耗时
    uint64_t m_acceptedAt;
    // Monotonic time when the verified call is handed to the dispatcher.
    uint64_t m_enqueuedAt;
    // 原来源，不能被body覆盖
    NetInterfaceOrigin m_origin;
    // 不含NRP2的请求体
    std::vector<uint8_t> m_body;
    // 工作执行者核验的本机资源路径，不进入网络响应
    std::string m_filePath;
    // 上传阶段任务归属，释放预留时使用
    std::string m_uploadId;
    // 已核实的账户证明，返回客户端共享SDK
    std::vector<uint8_t> m_proof;
    // 实际统一身份
    CookGatewayIdentity m_identity;
    // 取消只写标志，不释放在途业务资源
    std::atomic<bool> m_cancelled;
    // One worker publishes once; the network owner consumes the payload.
    std::vector<uint8_t> m_resultBody;
    uint32_t m_resultStatus;
    std::atomic<bool> m_resultReady;
};

/** 工作执行者完成的有界响应 */
struct CookGatewayReply
{
    /** 初始化成功传输，业务状态另由body表示 */
    CookGatewayReply();
    // 对应根请求
    std::shared_ptr<CookGatewayCall> m_call;
    // NetInterfaceRpcStatus
    uint32_t m_status;
    // 完整业务体，不含NRP2
    std::vector<uint8_t> m_body;
};

/** 网络到调度者的有界输入及多个有限Task的完成队列 */
struct CookGatewayQueue
{
    /** 默认停止标志为false，预算计数为0 */
    CookGatewayQueue();
    bool initialize();
    std::unique_ptr<NetExecution> m_execution;
    void publish(CookGatewayReply& reply);
    void collect(std::deque<CookGatewayReply>& output);
    LockFreeQueue<std::shared_ptr<CookGatewayCall>> m_input;
    // Only the network executor reserves and releases slots and byte credits.
    std::array<std::shared_ptr<CookGatewayCall>, 32> m_running;
    std::atomic<bool> m_completed;
    Semaphore m_wake;
    // 已接纳请求体字节
    size_t m_bytes;
    // 在途工作数
    uint32_t m_count;
    // 协作停止
    std::atomic<bool> m_stop;
    // 执行者实际退出
    std::atomic<bool> m_done;
    // 已投递但尚未真正返回的有限工作Task
    std::atomic<uint32_t> m_activeTasks;
    // 网络执行者退出后才能停止ProcessWork和销毁宿主
    std::atomic<bool> m_networkDone;
    // 已认证网关端点，仅启动诊断使用
    std::atomic<uint64_t> m_endpoint;
};

/** 单次Cook网关启动参数，密钥不放入日志或命令行 */
struct CookGatewayConfiguration
{
    /** 安全默认值，网关需明确启用 */
    CookGatewayConfiguration();
    /** 擦除服务秘密 */
    ~CookGatewayConfiguration();
    bool m_enabled;
    bool m_legacyHttp;
    uint32_t m_product;
    uint32_t m_gatewayPid;
    uint32_t m_protocol;
    uint32_t m_runForMs;
    std::string m_gatewayProcess;
    std::string m_hostname;
    std::string m_authority;
    std::string m_stopFile;
    std::string m_exportPath;
    uint8_t m_secret[32];
};

/** 内部Account调用状态；编号来自NetSenderService，不另建计数器 */
struct CookGatewayAuthentication
{
    /** 默认尚未发送 */
    CookGatewayAuthentication();
    std::shared_ptr<CookGatewayCall> m_call;
    uint32_t m_operation;
    bool m_sent;
    std::vector<uint8_t> m_body;
};
