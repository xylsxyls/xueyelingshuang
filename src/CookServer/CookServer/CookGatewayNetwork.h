#pragma once
#include "CookGatewayModels.h"
#include "CookGatewayFiles.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

/** ProcessWork服务通道和A/B关联的唯一网络执行者 */
class CookGatewayEventTask;

class CookGatewayNetwork : public CTask, private NetSenderServiceListener,
    public std::enable_shared_from_this<CookGatewayNetwork>
{
  public:
    /** 引用由宿主保证生命周期
    @param [in] configuration 本轮安全配置
    @param [in] queue 业务工作队列
    @param [in] io 生命周期宿主拥有的文件执行者
    @param [in] api 元数据的非阻塞提交边界
    @param [in] threadId 本网络执行者的管理器ID
    */
    CookGatewayNetwork(const CookGatewayConfiguration& configuration, CookGatewayQueue& queue, NetFileIo& io,
        CookApiService& api, uint32_t threadId);
    /** 有限推进一次网络；同优先级重投，让回调封装的Task获得执行机会 */
    virtual void doTask();
    /** 通知停止，不跨线程关闭网络对象 */
    virtual void stopTask();

    /** 仅网络执行者调用，投递已复制的回调事件
    @param [in] task 有限协议Task
    @param [in] first 是否第一次提交，重试不增加接纳计数
    @return 是否成功投递
    */
    bool postEvent(const std::shared_ptr<CookGatewayEventTask>& task, bool first);

    /** 协议Task在回调外处理状态，不进行业务I/O
    @param [in] isFrame 是否为帧事件
    @param [in] endpoint ready端点，0表示关闭
    @param [in] frame 独占帧副本
    @param [in] origin 可信来源副本
    @param [in] receivedAt 接收时的单调毫秒
    @param [in] connection 接收时的物理连接代次
    @param [in] cancelled 本事件停止标记
    @return false为无副作用背压，稍后重投
    */
    bool processEvent(bool isFrame, uint64_t endpoint, const NetInterfaceFrame& frame,
        const NetInterfaceOrigin& origin, uint64_t receivedAt, uint64_t connection, bool cancelled);

    /** 释放事件接纳预算
    @param [in] frame 帧事件非空，连接状态事件为空
    */
    void eventFinished(const NetInterfaceFrame* frame);

  private:
    /** 网关认证完成，保存服务代次
    @param [in] endpoint 新端点
    */
    virtual void onServiceReady(uint64_t endpoint);
    /** 有界接纳根请求或账户回应
    @param [in] frame 借用消息
    @param [in] origin 可信根来源
    @return 是否消费，false无副作用
    */
    virtual bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);
    /** 作废旧代次
    @param [in] reason 关闭原因
    */
    virtual void onServiceClosed(int32_t reason);
    /** 回调外解析和关联协议，不运行账户存储、TTS或FFmpeg
    @param [in] frame 本事件拥有的帧
    @param [in] origin 可信来源
    @param [in] receivedAt 原始接收时间
    @return 是否消费
    */
    bool receiveFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin, uint64_t receivedAt);
    /** 推进一次服务及异步收尾 */
    void advance();
    /** 清除旧关联，工作对象仍由业务执行者释放 */
    void abandon();
    /** 发送内部子请求和已完成回应 */
    void flush();
    /** 入业务队列，无外部调用
    @param [in] call 已取得账户回应的根请求
    @return 是否接纳
    */
    bool enqueue(const std::shared_ptr<CookGatewayCall>& call);
    /** 根回应入有界输出队列
    @param [in] call 根请求
    @param [in] status RPC结果
    @param [in] body 原业务字节
    */
    void complete(const std::shared_ptr<CookGatewayCall>& call, uint32_t status, const std::vector<uint8_t>& body);
    /** 未接纳根请求时快速回应
    @param [in] frame 根帧
    @param [in] status RPC结果
    @return true已消费或连接终止；false无副作用背压
    */
    bool reject(const NetInterfaceFrame& frame, uint32_t status);
    /** TLS强随机桥接
    @param [in] context 忽略
    @param [out] bytes 随机字节
    @param [in] size 字节数
    @return NI结果
    */
    static int32_t entropy(void* context, uint8_t* bytes, uint32_t size);
    /** 单调时间，不使用客户端UTC
    @return 毫秒
    */
    static uint64_t now();

  private:
    const CookGatewayConfiguration& m_configuration;
    CookGatewayQueue& m_queue;
    NetSenderLocalInbox m_inbox;
    std::unique_ptr<NetSenderService> m_service;
    std::map<uint64_t, std::shared_ptr<CookGatewayCall>> m_calls;
    std::map<uint64_t, CookGatewayAuthentication> m_authentication;
    std::deque<CookGatewayReply> m_completed;
    uint64_t m_epoch;
    size_t m_bytes;
    CookGatewayFiles m_files;
    // 固定网络threadId，所有poll/send及协议Task都在此线程
    uint32_t m_threadId;
    // 首次推进和接收器生命周期
    bool m_started;
    bool m_receiving;
    bool m_closing;
    bool m_reconnect;
    // 同一根/文件流只保留一帧，慢文件不挡其他根；总量仍受预算限制
    std::map<std::pair<uint32_t, uint64_t>, uint32_t> m_pendingFrames;
    // 所有已复制正文的字节预算
    size_t m_eventBytes;
    // 状态事件及帧事件的接纳数
    size_t m_pendingEvents;
    // 下次网关发现的单调时间
    uint64_t m_retry;
    // 每次建立或销毁物理服务递增，拒绝旧排队事件
    uint64_t m_connection;
    // 仅通知网络Task停止
    std::atomic<bool> m_exit;
};