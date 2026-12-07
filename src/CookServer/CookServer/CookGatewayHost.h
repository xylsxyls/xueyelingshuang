#pragma once
#include "CookGatewayModels.h"
#include "NetWork/NetWorkAPI.h"
class CookApiService;

/** Cook网关运行资源，实际任务退出后才释放业务引用 */
class CookGatewayHost
{
  public:
    /** 保存配置和业务引用
    @param [in] configuration 已校验启动参数
    @param [in] api 业务层
    */
    CookGatewayHost(const CookGatewayConfiguration& configuration, CookApiService& api);
    /** 收敛本宿主任务 */
    ~CookGatewayHost();
    /** 创建有上限的线程组、独占调度者和网络执行者
    @return 是否成功调度
    */
    bool start();
    /** 协作停止、等待实际退出并注销任务执行者 */
    void stop();
    /** 已认证服务端点，只作就绪判断
    @return 0或当前端点
    */
    uint64_t endpoint() const;
    /** 任务已自行停止或失效
    @return 是否需要宿主结束
    */
    bool failed() const;
    /** 严格解析启动参数，网关启用时必需CA和服务秘密
    @param [in] arguments UTF8参数
    @param [out] configuration 安全配置
    @param [out] message 不含秘密的失败说明
    @return 是否有效
    */
    static bool parse(const std::vector<std::string>& arguments, CookGatewayConfiguration& configuration, std::string& message);

  private:
    /** 创建固定执行线程，部分成功也登记以便最终回收
    @param [in] count 已校验数量
    @param [out] threads 所属线程ID
    @return 是否全部成功
    */
    bool createExecutors(int32_t count, std::vector<uint32_t>& threads);

  private:
    CookGatewayConfiguration m_configuration;
    CookApiService& m_api;
    CookGatewayQueue m_queue;
    NetFileIo m_fileIo;
    uint32_t m_networkThread;
    uint32_t m_workerThread;
    // 仅宿主创建和回收，网络及调度任务收敛后才能Uninit
    std::vector<uint32_t> m_businessThreads;
    std::vector<uint32_t> m_voiceThreads;
    std::vector<uint32_t> m_mediaThreads;
    // 排程只读计算独立执行，不能排在封面解码后面
    std::vector<uint32_t> m_planThreads;
};