#pragma once
#include <QString>
#include <QtCore/qlogging.h>

/** 将 Qt 和 DialogManager 的诊断转交给宿主日志；须覆盖所有窗口与账号任务的生命周期。 */
class BatchPrinterDiagnostics
{
public:
    BatchPrinterDiagnostics(const QString& directory, bool enabled);
    ~BatchPrinterDiagnostics();
    bool ready() const { return m_ready; }
private:
    Q_DISABLE_COPY(BatchPrinterDiagnostics)
    bool m_ready;
    QtMessageHandler m_previous;
};
