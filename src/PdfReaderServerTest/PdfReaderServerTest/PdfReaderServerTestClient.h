#pragma once
#define PDFREADERCORE_USE_C_API
#include "PdfReaderCore/PdfReaderCoreAPI.h"
#include "PdfReaderRequestMetrics.h"
#include <functional>
#include <string>

/** 集成测试使用正式Core C接口，不在测试端伪造Account响应或直接发放VIP
*/
class PdfReaderServerTestClient
{
public:
    /** 创建真实Core客户端并固定隔离网关PID
    */
    explicit PdfReaderServerTestClient(int32_t gatewayPid, uint32_t refreshMs = 10000);
    /** 在console测试最外层回收真实Core句柄及其执行者
    */
    ~PdfReaderServerTestClient();
    /** 显式停止并销毁本测试拥有的句柄，幂等；用于测量退出预算
    */
    void close();
    /** 读取测试拥有的逐接口终态账目，不从快照猜测网络延迟
    @return 存活至本客户端销毁的采集器
    */
    PdfReaderRequestMetrics& metrics();
    /** 读取不含凭据的展示副本，不据此在测试端伪造权益
    */
    PdfReaderCoreAccountSnapshot snapshot() const;
    /** console测试等待真实终态，最多timeout毫秒；GUI不使用此同步辅助
    */
    PdfReaderCoreAccountSnapshot wait(const std::function<bool(const PdfReaderCoreAccountSnapshot&)>& predicate,
                                      uint32_t timeout = 12000);
    /** 提交真实Core操作并等待有界终态，仅供console集成测试
    */
    PdfReaderCoreAccountSnapshot operation(uint32_t action, const std::string& login = std::string(),
                                           const std::string& password = std::string(),
                                           const std::string& answer = std::string());

private:
    /** 禁止复制拥有句柄或任务的对象，避免重复回收
    */
    PdfReaderServerTestClient(const PdfReaderServerTestClient&);
    PdfReaderServerTestClient& operator=(const PdfReaderServerTestClient&);
    // 分配模块创建的C ABI句柄，最外层退出时调用对应销毁入口
    PdfReaderAccountHandle m_handle;
    // 诊断回调仅借用该对象，Core Destroy回收执行者后才析构
    PdfReaderRequestMetrics m_metrics;
};