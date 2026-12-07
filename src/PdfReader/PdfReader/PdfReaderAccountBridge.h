#pragma once
#define PDFREADERCORE_USE_C_API
#include "PdfReaderCore/PdfReaderCoreAPI.h"
#include <QString>

/** GUI账号门面，只通过Core唯一API头的C接口提交和读快照
*/
class PdfReaderAccountBridge
{
public:
    /** main启动正常阶段构造；start=false供未联网的界面/配置验证
    */
    explicit PdfReaderAccountBridge(const PdfReaderCoreAccountConfig& config, bool start = true);
    /** GUI对象/事件循环退出后由最外层销毁，回收Core拥有的账号线程
    */
    ~PdfReaderAccountBridge();
    /** 提交用户输入并擦除GUI临时密码副本，返回AccountResult
    */
    int32_t submit(uint32_t action, const QString& login = QString(), const QString& password = QString(),
                   const QString& answer = QString());
    /** 展示快照，不提供token或离线授权
    */
    PdfReaderCoreAccountSnapshot snapshot() const;
    /** GUI关闭时只通知停止，不等待线程
    */
    void stop();

private:
    PdfReaderAccountBridge(const PdfReaderAccountBridge&);
    PdfReaderAccountBridge& operator=(const PdfReaderAccountBridge&);
    // 分配模块创建的C ABI句柄，最外层退出时调用对应销毁入口
    PdfReaderAccountHandle m_handle;
};