#pragma once
#include "CookGatewayModels.h"
#include "NetWork/NetWorkAPI.h"
class CookApiService;

/** 单个文件的网络状态；磁盘操作只交给共享异步I/O执行者 */
struct CookGatewayFile
{
  public:
    // 根授权及可信来源，存活到文件收敛
    std::shared_ptr<CookGatewayCall> m_call;
    // 原生流号和后端授权，网关映射为客户端流号
    NetInterfaceFileInfo m_info;
    // 独占传输驱动器，done后释放
    std::unique_ptr<NetFileTransfer> m_flow;
    // 控制逻辑在途I/O号，0表示没有
    uint64_t m_job;
    // 尚未交给传输驱动器的句柄
    uint64_t m_file;
    // 上一次控制I/O类型，100表示已启动流
    uint32_t m_phase;
    // 首个失败原因，0为运行中
    int32_t m_failure;
    // 根授权回应已接纳
    bool m_granted;
    // 只生成一次根终态
    bool m_replied;
    // 上传元数据预留已经释放或提交
    bool m_uploadEnded;
    // 失败撤销已经发给网关
    bool m_notified;

  public:
    /** 初始状态没有句柄或在途I/O */
    CookGatewayFile();

    /** 擦除授权信息 */
    ~CookGatewayFile();
};

/** Cook媒体文件宿主，不重新实现框架文件协议、摘要或流控 */
class CookGatewayFiles
{
  public:
    /** 借用资源至done
    @param [in] io 宿主初始化的文件执行者
    @param [in] api 上传元数据提交接口
    @param [in] product 本服务号
    */
    CookGatewayFiles(NetFileIo& io, CookApiService& api, uint32_t product);
    /** 当前端点活跃数，用于限制每连接两个文件
    @param [in] endpoint 可信端点，0表示全部
    @return 数量
    */
    size_t count(uint64_t endpoint = 0) const;
    /** 接管工作执行者完成的文件预检，不做同步文件操作
    @param [in] reply 工作结果
    */
    void prepare(const CookGatewayReply& reply);
    /** 驱动I/O和网络输出，业务锁忙或网络满留待下轮
    @param [in] service 当前通道，可空表示正在退出
    @param [in] nowMs 单调毫秒
    @param [out] replies 就绪的根响应
    */
    void poll(NetSenderService* service, uint64_t nowMs, std::deque<CookGatewayReply>& replies);
    /** 有效文件控制查询或撤销
    @param [in,out] reply 已由账户服务认证的请求/结果
    */
    void control(CookGatewayReply& reply);
    /** 接纳文件帧
    @param [in] frame 网关已验证帧
    @param [in] origin 可信来源
    @return false仅表示无副作用背压
    */
    bool accept(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);
    /** 根授权回应已接纳后才允许发送文件
    @param [in] root 原根号
    */
    void granted(uint64_t root);
    /** 全部取消，仍需poll至done */
    void cancel();
    /** 不再持有句柄、任务或上传预留
    @return 是否收敛
    */
    bool done() const;

  private:
    /** 非阻塞提交单个文件工作
    @param [in,out] file 文件状态
    @param [in] operation I/O类型
    @return NI结果
    */
    int32_t submit(CookGatewayFile& file, uint32_t operation);
    /** 生成授权及启动共享传输
    @param [in,out] file 已打开且已取得摘要
    @param [in] nowMs 单调时间
    @return NI结果
    */
    int32_t start(CookGatewayFile& file, uint64_t nowMs);

  private:
    // 借用宿主的异步文件执行者
    NetFileIo& m_io;
    // 上传元数据的非阻塞提交边界
    CookApiService& m_api;
    // 固定产品号
    uint32_t m_product;
    // 原生流号高水位，不复用
    uint64_t m_lastStream;
    // 至多八个活跃文件，端点至多两个
    std::vector<std::shared_ptr<CookGatewayFile>> m_files;
};