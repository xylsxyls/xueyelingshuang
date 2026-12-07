#include "PdfReaderAccountBridge.h"
#include "LogManager/LogManagerAPI.h"
#include <QByteArray>
#include <cstring>

PdfReaderAccountBridge::PdfReaderAccountBridge(const PdfReaderCoreAccountConfig& config, bool start) :
m_handle(pdfReaderAccountCreate())
{
    if (start)
    {
        const int32_t result = pdfReaderAccountStart(m_handle, &config);
        if (result != 0)
        {
            LOGWARNING("PdfReader account startup unavailable result=%d", result);
        }
    }
}

PdfReaderAccountBridge::~PdfReaderAccountBridge()
{
    pdfReaderAccountDestroy(m_handle);
}

int32_t PdfReaderAccountBridge::submit(uint32_t action, const QString& login, const QString& password,
                                       const QString& answer)
{
    const QByteArray loginBytes = login.toUtf8();
    QByteArray passwordBytes = password.toUtf8();
    const QByteArray answerBytes = answer.toUtf8();
    const int32_t result = pdfReaderAccountSubmit(m_handle, action, loginBytes.constData(), passwordBytes.constData(),
                                                  answerBytes.constData());
    if (!passwordBytes.isEmpty())
    {
        std::memset(passwordBytes.data(), 0, static_cast<size_t>(passwordBytes.size()));
    }
    return result;
}

PdfReaderCoreAccountSnapshot PdfReaderAccountBridge::snapshot() const
{
    PdfReaderCoreAccountSnapshot snapshot = {};
    snapshot.m_structSize = sizeof(snapshot);
    pdfReaderAccountSnapshot(m_handle, &snapshot);
    return snapshot;
}

void PdfReaderAccountBridge::stop()
{
    pdfReaderAccountStop(m_handle);
}