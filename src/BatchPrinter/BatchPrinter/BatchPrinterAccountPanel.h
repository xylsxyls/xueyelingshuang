#pragma once
#include <QtGlobal>
class WindowTitleBar;
class BatchPrinterAccountBridge;

/** 应用在 GUI 线程持有账号弹框注册，生命周期覆盖所有产品窗口。 */
class BatchPrinterAccountDialogs
{
public:
    BatchPrinterAccountDialogs();
    ~BatchPrinterAccountDialogs();
    /** 打开或激活所属主窗口的非模态账号弹框，返回管理器分配的窗口 ID。 */
    static quint64 open(WindowTitleBar& titleBar, BatchPrinterAccountBridge& account);
    /** 关闭这个主窗口的账号弹框并清除 ID，重复调用安全。 */
    static void close(quint64& id);
private:
    Q_DISABLE_COPY(BatchPrinterAccountDialogs)
};
