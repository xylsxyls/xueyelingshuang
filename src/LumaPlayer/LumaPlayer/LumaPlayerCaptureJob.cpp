#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "Config.h"
#include "CStringManager/CStringManagerAPI.h"
#include "LumaPlayerCaptureJob.h"
#include <QFile>
#include <QDir>
#include <QTemporaryFile>
#include <QFileInfo>
#include <QUuid>
#include <QImageWriter>

LumaPlayerCaptureJob::LumaPlayerCaptureJob() :
m_mode(0),
m_crop(),
m_fps(30),
m_done(false),
m_progress(0),
m_stop(false),
m_success(false)
{

}

void LumaPlayerCaptureJob::stopTask()
{
    m_stop.store(true);
}

int LumaPlayerCaptureJob::progress(int value, void* user)
{
    LumaPlayerCaptureJob* job = static_cast<LumaPlayerCaptureJob*>(user);
    job->m_progress.store(value);
    return job->m_stop.load() ? 0 : 1;
}

void LumaPlayerCaptureJob::device(int32_t input, const char* token, const char* name, void* user)
{
    LumaPlayerCaptureJob* job = static_cast<LumaPlayerCaptureJob*>(user);
    if (input)
    {
        job->m_inputs.append(QString::fromUtf8(name));
        job->m_inputTokens.append(QByteArray(token));
    }
    else
    {
        job->m_outputs.append(QString::fromUtf8(name));
        job->m_outputTokens.append(QByteArray(token));
    }
}

void LumaPlayerCaptureJob::doTask()
{
    QString temporary;
    try
    {
        if (m_stop.load())
        {
            m_error = g_config.m_captureCanceled;
        }
        else if (m_mode == 0)
        {
            m_success = lumaPlayerCoreCaptureDevices(&LumaPlayerCaptureJob::device, this) == 0;
            if (!m_success)
            {
                m_error = g_config.m_captureEnumerationFailed;
            }
        }
        else if (m_mode != 3 && (m_path.isEmpty() || QFileInfo::exists(m_path)))
        {
            m_error = g_config.m_captureExists;
        }
        else
        {
            if (m_mode == 3)
            {
                QTemporaryFile reservation(QDir::tempPath() + QStringLiteral("/LumaPlayer-screen-XXXXXX.mp4"));
                reservation.setAutoRemove(false);
                if (reservation.open())
                {
                    temporary = reservation.fileName();
                }
            }
            else
            {
                temporary = m_path + QStringLiteral(".") + QUuid::createUuid().toString().remove('{').remove('}') +
                    (m_mode == 1 ? QStringLiteral(".part.png") : QStringLiteral(".part.mp4"));
            }
            if (temporary.isEmpty())
            {
                m_error = g_config.m_captureFailure;
                m_done.store(true, std::memory_order_release);
                return;
            }
            if (m_mode == 1)
            {
                QImageWriter writer(temporary, "png");
                m_success = !m_frame.isNull() && writer.write(m_frame);
                m_error = m_success ? QString() : writer.errorString();
            }
            else if (m_mode == 4)
            {
                // 跨磁盘复制、flush和提交在工作线程执行，GUI不等待文件I/O。
                QFile source(m_source);
                QFile destination(temporary);
                m_success = source.open(QIODevice::ReadOnly) && destination.open(QIODevice::WriteOnly);
                QByteArray block(1024 * 1024, 0);
                const qint64 size = m_success ? source.size() : 0;
                qint64 copied = 0;
                while (m_success && !m_stop.load(std::memory_order_acquire))
                {
                    const qint64 read = source.read(block.data(), block.size());
                    if (read <= 0)
                    {
                        m_success = read == 0 && copied == size;
                        break;
                    }
                    m_success = destination.write(block.constData(), read) == read;
                    copied += read;
                    m_progress.store(size > 0 ? static_cast<int>(static_cast<double>(copied) / size * 99) : 0);
                }
                m_success = m_success && !m_stop.load(std::memory_order_acquire) && destination.flush();
                m_error = m_success ? QString() : g_config.m_captureFailure;
                source.close();
                destination.close();
            }
            else
            {
                char error[2048] = {};
                int32_t result = LumaPlayerCoreCResultInvalidParam;
                if (m_mode == 2)
                {
                    result = lumaPlayerCoreCropVideo(m_source.toUtf8().constData(), temporary.toUtf8().constData(),
                        &m_crop, &LumaPlayerCaptureJob::progress, this, error, sizeof(error));
                }
                else if (m_mode == 3)
                {
                    LumaPlayerCoreCScreenOptions options = {};
                    options.m_x = m_screen.x();
                    options.m_y = m_screen.y();
                    options.m_width = m_screen.width();
                    options.m_height = m_screen.height();
                    options.m_framesPerSecond = m_fps;
                    options.m_outputDevice = m_outputToken.constData();
                    options.m_microphoneDevice = m_inputToken.constData();
                    result = lumaPlayerCoreRecordScreen(temporary.toUtf8().constData(), &options,
                        &LumaPlayerCaptureJob::progress, this, error, sizeof(error));
                }
                m_success = result == LumaPlayerCoreCResultSuccess;
                m_error = QString::fromUtf8(error);
                if (!m_success && m_error.isEmpty())
                {
                    m_error = QString::fromStdWString(CStringManager::Format(g_config.m_captureResultFormat.toStdWString().c_str(), result));
                }
            }
            if (m_success && m_mode != 3 && m_stop.load())
            {
                m_success = false;
                m_error = g_config.m_captureCanceled;
            }
            if (m_success && m_mode == 3)
            {
                m_path = temporary;
                temporary.clear();
            }
            else if (m_success)
            {
                // 同目录提交；QFile::rename不覆盖同名文件，竞争产生目标时保留临时成品。
                if (!QFile::rename(temporary, m_path))
                {
                    m_success = false;
                    m_error = QString::fromStdWString(CStringManager::Format(g_config.m_captureCommitFormat.toStdWString().c_str(), temporary.toStdWString().c_str()));
                    temporary.clear();
                }
                else if (m_mode == 4 && !QFile::remove(m_source))
                {
                    m_error = QString::fromStdWString(CStringManager::Format(g_config.m_captureRemoveFormat.toStdWString().c_str(), m_source.toStdWString().c_str()));
                }
            }

        }
    }
    catch (...)
    {
        m_success = false;
        m_error = g_config.m_captureFailure;
    }
    if (!m_success && m_mode == 4)
    {
        // 任一失败路径都告知仍可找回的原录制，包含提交失败和异常边界。
        m_error += QString::fromStdWString(CStringManager::Format(g_config.m_captureCommitFormat.toStdWString().c_str(), m_source.toStdWString().c_str()));
    }
    if (!temporary.isEmpty() && QFileInfo::exists(temporary))
    {
        if (!QFile::remove(temporary))
        {
            m_error += QString::fromStdWString(CStringManager::Format(g_config.m_captureRemoveFormat.toStdWString().c_str(), temporary.toStdWString().c_str()));
        }
    }
    m_done.store(true, std::memory_order_release);
}