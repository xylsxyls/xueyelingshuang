#pragma once
#ifndef BATCHPRINTERCORE_USE_C_API
#define BATCHPRINTERCORE_USE_C_API
#endif
#include "BatchPrinterCore/BatchPrinterCoreAPI.h"
#include <QObject>
#include <QString>

/** GUI账号门面，只通过Core唯一API头的C接口提交和读快照
*/
class BatchPrinterAccountBridge : public QObject
{
public:
    /** main启动正常阶段构造；start=false供未联网的界面/配置验证
    */
    explicit BatchPrinterAccountBridge(const BatchPrinterCoreAccountConfig& config, bool start = true);
    /** GUI对象/事件循环退出后由最外层销毁，回收Core拥有的账号线程
    */
    ~BatchPrinterAccountBridge();
    /** 提交用户输入并擦除GUI临时密码副本，返回AccountResult
    */
    int32_t submit(uint32_t action, const QString& login = QString(), const QString& password = QString(),
                   const QString& answer = QString());
    /** 展示快照，不提供token或离线授权
    */
    BatchPrinterCoreAccountSnapshot snapshot() const;
    /** GUI关闭时只通知停止，不等待线程
    */
    void stop();

private:
    BatchPrinterAccountBridge(const BatchPrinterAccountBridge&);
    BatchPrinterAccountBridge& operator=(const BatchPrinterAccountBridge&);
    // 分配模块创建的C ABI句柄，最外层退出时调用对应销毁入口
    BatchPrinterAccountHandle m_handle;
};
