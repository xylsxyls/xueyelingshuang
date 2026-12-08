#pragma once
#define ACCOUNT_USE_C
#include "Account/AccountAPI.h"
#include <vector>

/** 仅用公开Account接口验证提交接线；不能作为真实认证或VIP证据
*/
class BatchPrinterAccountSenderTest
{
public:
    /** 检查一次提交、prepared先行及失败取消，不启动网络
    */
    static void run();

private:
    /** 初始化有限发送器记录，不提供任何服务响应
    */
    BatchPrinterAccountSenderTest();
    /** 借用表中的原号分配入口
    @param [in] context 本测试实例
    @param [in] product 预期106
    @param [in] operation 预期查询渠道
    @param [in] timeout 原始总期限
    @param [out] id 精确64位预留号
    @return NetInterfaceResult
    */
    static int32_t begin(void* context, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t* id);
    /** 提交前登记，必须先于post
    @param [in] context 本测试实例
    @param [in] id 本次原号
    @param [in] operation 原始操作
    @return 本例指定接纳或拒绝状态
    */
    static int32_t prepared(void* context, uint64_t id, uint32_t operation);
    /** 复制提交正文并检查时序，不构造业务响应
    @param [in] context 本测试实例
    @param [in] id 已登记原号
    @param [in] bytes 借用编码正文
    @param [in] size 正文长度
    @return 本例指定post接纳状态
    */
    static int32_t post(void* context, uint64_t id, const uint8_t* bytes, uint32_t size);
    /** 只记录本次失败预留的取消
    @param [in] context 本测试实例
    @param [in] id 原始预留号
    @return NetInterfaceResult
    */
    static int32_t cancel(void* context, uint64_t id);
    // 本例递增的高位请求号，用来发现截断或错号
    uint64_t m_id;
    // begin/prepared/post/cancel各自调用次数
    uint32_t m_begins;
    uint32_t m_prepared;
    uint32_t m_posts;
    uint32_t m_cancels;
    // 故意注入的未接纳状态，不模拟实际网络或业务成功
    int32_t m_prepareResult;
    int32_t m_postResult;
    // 任一步原号/操作/次序不符即保持失败
    bool m_bad;
    // post回调的拥有副本，Account返回后仍可检查并主动擦除
    std::vector<uint8_t> m_body;
};