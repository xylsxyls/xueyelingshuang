#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayerHelper.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "Config.h"
#include "CStringManager/CStringManagerAPI.h"
#include <QCoreApplication>
#ifdef Q_OS_ANDROID
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#endif
#include <QPainter>
#include <algorithm>
#include <cctype>
#include <cwchar>
#include <string>
#ifdef _WIN32
#include <Windows.h>
#endif

QString LumaPlayerHelper::karaokeRuntimePath()
{
    const QString path = QString::fromLocal8Bit(qgetenv("LUMAPLAYER_ORT_RUNTIME"));
    if (!path.isEmpty())
    {
        return path;
    }
#ifdef Q_OS_WIN
    return QCoreApplication::applicationDirPath() + QStringLiteral("/onnxruntime.dll");
#elif defined(Q_OS_MAC)
    return QCoreApplication::applicationDirPath() + QStringLiteral("/libonnxruntime.dylib");
#else
    return QCoreApplication::applicationDirPath() + QStringLiteral("/libonnxruntime.so");
#endif
}

QString LumaPlayerHelper::karaokeModelPath()
{
    const QString path = QString::fromLocal8Bit(qgetenv("LUMAPLAYER_VOCAL_MODEL"));
    if (!path.isEmpty())
    {
        return path;
    }
#ifdef Q_OS_ANDROID
    // ORT opens the model with native file IO. Materialize the APK asset atomically.
    const QString name = QStringLiteral("UVR-MDX-NET-Inst_HQ_5.onnx");
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QLatin1Char('/') + QCoreApplication::applicationVersion();
    QFile asset(QStringLiteral("assets:/") + name);
    if (!asset.open(QIODevice::ReadOnly) || !QDir().mkpath(cache))
        return QString();
    const QString filename = QDir(cache).filePath(name);
    if (QFileInfo(filename).isFile() && QFileInfo(filename).size() == asset.size())
        return filename;
    QSaveFile output(filename);
    if (!output.open(QIODevice::WriteOnly))
        return QString();
    while (!asset.atEnd())
    {
        const QByteArray block = asset.read(1024 * 1024);
        if (block.isEmpty() || output.write(block) != block.size())
            return QString();
    }
    return output.commit() ? filename : QString();
#else
    return QCoreApplication::applicationDirPath() + QStringLiteral("/UVR-MDX-NET-Inst_HQ_5.onnx");
#endif
}

uint32_t LumaPlayerHelper::prepareKaraokeRuntime()
{
#ifdef _WIN32
    // Pin the selected CRT before native file-dialog extensions can load an older copy.
    static const DWORD s_error = []() -> DWORD
    {
        wchar_t path[32768];
        const DWORD capacity = static_cast<DWORD>(sizeof(path) / sizeof(path[0]));
        const DWORD length = GetModuleFileNameW(nullptr, path, capacity);
        if (length == 0)
        {
            return GetLastError();
        }
        if (length >= capacity)
        {
            return ERROR_INSUFFICIENT_BUFFER;
        }
        DWORD directoryLength = length;
        while (directoryLength > 0 && path[directoryLength - 1] != L'\\' && path[directoryLength - 1] != L'/')
        {
            --directoryLength;
        }
        if (directoryLength == 0)
        {
            return ERROR_BAD_PATHNAME;
        }
        const wchar_t* names[] = { L"vcruntime140.dll", L"vcruntime140_1.dll", L"msvcp140.dll", L"msvcp140_1.dll" };
        const DWORD count = static_cast<DWORD>(sizeof(names) / sizeof(names[0]));
        DWORD localCount = 0;
        for (DWORD index = 0; index < count; ++index)
        {
            const size_t nameLength = std::wcslen(names[index]);
            if (directoryLength + nameLength >= capacity)
            {
                return ERROR_INSUFFICIENT_BUFFER;
            }
            std::copy(names[index], names[index] + nameLength + 1, path + directoryLength);
            const DWORD attributes = GetFileAttributesW(path);
            if (attributes != INVALID_FILE_ATTRIBUTES)
            {
                if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
                {
                    return ERROR_BAD_EXE_FORMAT;
                }
                ++localCount;
            }
            else
            {
                const DWORD error = GetLastError();
                if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
                {
                    return error;
                }
            }
        }
        if (localCount == 0)
        {
            const HMODULE runtime = LoadLibraryExW(L"msvcp140.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            return runtime != nullptr ? ERROR_SUCCESS : GetLastError();
        }
        if (localCount != count)
        {
            return ERROR_FILE_NOT_FOUND;
        }
        for (DWORD index = 0; index < count; ++index)
        {
            const size_t nameLength = std::wcslen(names[index]);
            std::copy(names[index], names[index] + nameLength + 1, path + directoryLength);
            // References intentionally last for the process lifetime.
            if (LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
            {
                return GetLastError();
            }
        }
        return ERROR_SUCCESS;
    }();
    return s_error;
#else
    return 0;
#endif
}

int LumaPlayerHelper::clampInt(int value, int minValue, int maxValue)
{
    if (value < minValue)
    {
        return minValue;
    }
    if (value > maxValue)
    {
        return maxValue;
    }
    return value;
}

int64_t LumaPlayerHelper::clampTime100ns(int64_t value, int64_t minValue, int64_t maxValue)
{
    if (value < minValue)
    {
        return minValue;
    }
    if (value > maxValue)
    {
        return maxValue;
    }
    return value;
}

bool LumaPlayerHelper::isPlayingState(int32_t state)
{
    return state == LumaPlayerCoreCStatePlaying;
}

bool LumaPlayerHelper::isOpenedState(int32_t state)
{
    return state == LumaPlayerCoreCStateStopped ||
        state == LumaPlayerCoreCStatePlaying ||
        state == LumaPlayerCoreCStatePaused ||
        state == LumaPlayerCoreCStateSeeking ||
        state == LumaPlayerCoreCStateEnded;
}

bool LumaPlayerHelper::hasDebugArgument(const QStringList& arguments)
{
    for (int32_t index = 1; index < arguments.size(); ++index)
    {
        if (arguments.at(index).compare(QStringLiteral("debug"), Qt::CaseInsensitive) == 0)
        {
            return true;
        }
    }
    return false;
}

QString LumaPlayerHelper::formatTime(int64_t time100ns, bool withMillisecond)
{
    if (time100ns < 0)
    {
        time100ns = 0;
    }
    int64_t totalSeconds = time100ns / g_config.m_second100ns;
    int64_t hour = totalSeconds / 3600;
    int64_t minute = (totalSeconds / 60) % 60;
    int64_t second = totalSeconds % 60;
    if (!withMillisecond)
    {
        return QString::fromStdString(CStringManager::Format(g_config.m_timeTextFormat.c_str(),
            static_cast<int>(hour), static_cast<int>(minute), static_cast<int>(second)));
    }
    int64_t millisecond = (time100ns / g_config.m_millisecond100ns) % 1000;
    return QString::fromStdString(CStringManager::Format(g_config.m_preciseTimeTextFormat.c_str(),
        static_cast<int>(hour), static_cast<int>(minute), static_cast<int>(second), static_cast<int>(millisecond)));
}

void LumaPlayerHelper::paintLoadIcon(QPainter& painter, const QRect& rect, bool hover)
{
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(hover ? g_config.m_buttonHoverColor : g_config.m_buttonColor);
    painter.drawRoundedRect(rect, g_config.m_cornerRadius, g_config.m_cornerRadius);
    QPen pen(g_config.m_iconColor);
    pen.setWidthF(g_config.m_iconStroke);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.translate(rect.topLeft());
    painter.scale(rect.width() / g_config.m_iconCanvasSize, rect.height() / g_config.m_iconCanvasSize);
    painter.drawPath(g_config.m_loadIcon);
    painter.restore();
}

void LumaPlayerHelper::retireTaskThread(uint32_t threadId)
{
    if (threadId == 0)
    {
        return;
    }
    for (;;)
    {
        const CTaskThreadResult result = CTaskThreadManager::instance().uninit(threadId);
        if (result.m_status == CTaskThreadOk || result.m_status == CTaskThreadNotFound || result.m_status == CTaskThreadCallbackFailure)
        {
            return;
        }
        // 未成功注销不能释放任务借用的窗口/Core；暂忙与保护记录耗尽均由原owner重试。
        CSystem::sleepPrecise(1);
    }
}