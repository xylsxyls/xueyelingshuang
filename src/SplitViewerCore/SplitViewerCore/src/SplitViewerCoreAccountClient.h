#pragma once
#include "SplitViewerCoreAccountConfig.h"
#include "SplitViewerCoreAccountCommand.h"
#include "SplitViewerCoreAccountState.h"

class SplitViewerCoreAccountSession;

/** 纯C++账户接入门面；全部方法由同一CTask执行者调用，无Qt/自建线程。 */
class SplitViewerCoreAPI SplitViewerCoreAccountClient
{
public:
    /** 初始无SDK资源。 */
    SplitViewerCoreAccountClient();
    /** 在所属执行者收敛回调并释放SDK。 */
    ~SplitViewerCoreAccountClient();
    /** 初始化现有SDK，不授予本地账户合法性。
    @param [in] config 接入配置
    @return 是否创建成功，重复初始化拒绝
    */
    bool init(const SplitViewerCoreAccountConfig& config);
    /** 有界推进，只有实际Account响应才更新身份。 */
    void poll();

    /** 幂等请求停止；原执行者继续poll直到stopped，不在GUI等待
    */
    void close();

    /** 查询本实例运输是否实际停止
    @return 未初始化或已停止为true
    */
    bool stopped() const;
    /** 提交一个界面动作。
    @param [in] command 参数，调用时借用
    @return 仅表示接纳，不表示操作完成
    */
    bool submit(const SplitViewerCoreAccountCommand& command);
    /** 复制无秘密快照供宿主安全发布。
    @return 当前显示状态，非离线授权
    */
    SplitViewerCoreAccountState state() const;
    /** 所属执行者读取状态序号，无需每次poll复制字符串。
    @return 未初始化为0，其余为本会话状态序号
    */
    uint64_t revision() const;
    /** 所属执行者判断是否仍有业务在途。
    @return 已有在途操作为true
    */
    bool busy() const;
private:
    /** 禁止复制独占SDK资源。 */
    SplitViewerCoreAccountClient(const SplitViewerCoreAccountClient&);
    /** 禁止赋值独占SDK资源。 */
    SplitViewerCoreAccountClient& operator=(const SplitViewerCoreAccountClient&);
    // 本模块独占的实现；构造/销毁不跨CRT交换所有权。
    SplitViewerCoreAccountSession* m_session;
};