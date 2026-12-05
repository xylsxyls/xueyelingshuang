#pragma once
#include "NetSenderGatewayRegistry.h"
#include <functional>

// Supervisor私有上下文；当前对象归唯一生命周期执行者，不用静态布尔代替跨进程权威状态
class NetSenderGatewayCoordinator
{
public:
    /** 初始化空映射与未查询身份
    */
    NetSenderGatewayCoordinator();

    /** 取得固定boot路径并打开控制页，失败不建立用户私有替代物
    @param [in] create 是否允许首次建目录
    @return NetInterface结果码
    */
    int32_t open(bool create);

    /** head变化才读取、校验和替换完整本地缓存
    @return NetInterface结果码，失败不把旧缓存当新状态返回
    */
    int32_t load();

    /** 乐观事务；冲突时重读、重新计算，回调不得执行创建进程等外部副作用
    @param [in] action 输入本次完整本地候选，返回1修改、0无需修改、负数明确拒绝码
    @return 1提交、0未提交、负数错误
    */
    int32_t update(const std::function<int32_t(NetSenderGatewayRegistryState& state)>& action);

    /** 只清理经系统确认已死亡的业务记录；未知查询保留，清空本身不决定关闭
    @param [in,out] state 本次完整事务候选
    @return 移除过记录时true
    */
    static bool pruneBusinesses(NetSenderGatewayRegistryState& state);

public:
    // 固定本对象所处进程，fork后不得借用父进程上下文
    NetSenderGatewayProcess m_self;
    // 已打开的本boot控制存储
    NetSenderGatewayRegistry m_registry;
    // 最近完整验证的权威快照
    NetSenderGatewayRegistryState m_state;
    // 缓存快照的head，只有m_loaded时有效
    uint64_t m_head;
    // 是否已经打开自己的映射
    bool m_open;
    // 是否已经取得一份完整合法快照
    bool m_loaded;
};