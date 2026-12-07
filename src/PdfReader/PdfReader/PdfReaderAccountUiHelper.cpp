#include "PdfReaderAccountUiHelper.h"
#include "CStringManager/CStringManagerAPI.h"
#include <QDateTime>
#include <QPainter>

QString PdfReaderAccountUiHelper::category(const PdfReaderCoreAccountSnapshot& state)
{
    if (!state.m_authenticated)
    {
        return g_config.m_accountInvalidText;
    }
    if (!state.m_vipLevel)
    {
        return g_config.m_accountNormalText;
    }
    return QString::fromStdWString(
        CStringManager::Format(g_config.m_accountVipFormat.toStdWString().c_str(), state.m_vipLevel));
}

QString PdfReaderAccountUiHelper::identity(const PdfReaderCoreAccountSnapshot& state)
{
    return QString::fromStdWString(CStringManager::Format(g_config.m_accountIdentityFormat.toStdWString().c_str(),
                                                          QString::fromUtf8(state.m_login).toStdWString().c_str(),
                                                          category(state).toStdWString().c_str()));
}

QString PdfReaderAccountUiHelper::expiry(const PdfReaderCoreAccountSnapshot& state)
{
    if (!state.m_authenticated || state.m_vipLevel == 0)
    {
        return QString();
    }
    if (state.m_vipUntil > static_cast<uint64_t>(INT64_MAX) / 1000)
    {
        return QString();
    }
    const QDateTime time = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(state.m_vipUntil) * 1000);
    return QString::fromStdWString(
        CStringManager::Format(g_config.m_accountUntilFormat.toStdWString().c_str(),
                               time.toString(g_config.m_accountDateTimeFormat).toStdWString().c_str()));
}

QString PdfReaderAccountUiHelper::remaining(const PdfReaderCoreAccountSnapshot& state)
{
    if (!state.m_authenticated || !state.m_vipLevel || state.m_vipUntil <= state.m_serverUtc)
    {
        return QString();
    }
    const uint64_t seconds = state.m_vipUntil - state.m_serverUtc;
    return QString::fromStdWString(CStringManager::Format(g_config.m_accountRemainingFormat.toStdWString().c_str(),
                                                          static_cast<unsigned long long>(seconds / 60),
                                                          static_cast<unsigned long long>(seconds % 60)));
}

QString PdfReaderAccountUiHelper::result(int32_t code)
{
    return code >= 0 && code < g_config.m_accountResultTexts.size() ? g_config.m_accountResultTexts[code]
                                                                    : g_config.m_accountOfflineText;
}

QPixmap PdfReaderAccountUiHelper::demoQr()
{
    QPixmap pixmap(g_config.m_demoQrSize, g_config.m_demoQrSize);
    pixmap.fill(Qt::white);
    QPainter painter(&pixmap);
    painter.scale(pixmap.width() / 29.0, pixmap.height() / 29.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(g_config.m_titleTextColor);
    // 固定视觉素材，不编码任何收款内容；坐标属于图形数据。
    for (int y = 2; y < 27; ++y)
    {
        for (int x = 2; x < 27; ++x)
        {
            if (((x * 13 + y * 7 + x * y) % 11) < 5)
            {
                painter.drawRect(QRectF(x, y, 1, 1));
            }
        }
    }
    const QPoint origins[] = {QPoint(2, 2), QPoint(20, 2), QPoint(2, 20)};
    for (const QPoint& point : origins)
    {
        painter.fillRect(QRectF(point.x(), point.y(), 7, 7), g_config.m_titleTextColor);
        painter.fillRect(QRectF(point.x() + 1, point.y() + 1, 5, 5), Qt::white);
        painter.fillRect(QRectF(point.x() + 2, point.y() + 2, 3, 3), g_config.m_titleTextColor);
    }
    painter.fillRect(QRectF(6, 12, 17, 5), Qt::white);
    painter.setPen(g_config.m_titleTextColor);
    QFont font = painter.font();
    font.setPixelSize(3);
    font.setBold(true);
    painter.setFont(font);
    painter.drawText(QRectF(6, 12, 17, 5), Qt::AlignCenter, QStringLiteral("DEMO"));
    return pixmap;
}