#include "BatchPrinterAccountBridge.h"
#include "LogManager/LogManagerAPI.h"
#include <QByteArray>
#include <cstring>

BatchPrinterAccountBridge::BatchPrinterAccountBridge(const BatchPrinterCoreAccountConfig& config, bool start) :
m_handle(batchPrinterAccountCreate())
{
    if (start)
    {
        const int32_t result = batchPrinterAccountStart(m_handle, &config);
        if (result != 0)
        {
            LOGWARNING("BatchPrinter account startup unavailable result=%d", result);
        }
    }
}

BatchPrinterAccountBridge::~BatchPrinterAccountBridge()
{
    batchPrinterAccountDestroy(m_handle);
}

int32_t BatchPrinterAccountBridge::submit(uint32_t action, const QString& login, const QString& password,
                                       const QString& answer)
{
    const QByteArray loginBytes = login.toUtf8();
    QByteArray passwordBytes = password.toUtf8();
    const QByteArray answerBytes = answer.toUtf8();
    const int32_t result = batchPrinterAccountSubmit(m_handle, action, loginBytes.constData(), passwordBytes.constData(),
                                                  answerBytes.constData());
    if (!passwordBytes.isEmpty())
    {
        std::memset(passwordBytes.data(), 0, static_cast<size_t>(passwordBytes.size()));
    }
    return result;
}

BatchPrinterCoreAccountSnapshot BatchPrinterAccountBridge::snapshot() const
{
    BatchPrinterCoreAccountSnapshot snapshot = {};
    snapshot.m_structSize = sizeof(snapshot);
    batchPrinterAccountSnapshot(m_handle, &snapshot);
    return snapshot;
}

void BatchPrinterAccountBridge::stop()
{
    batchPrinterAccountStop(m_handle);
}