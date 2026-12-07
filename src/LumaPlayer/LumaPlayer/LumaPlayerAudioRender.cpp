#include "LumaPlayerHelper.h"
#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "Config.h"
#include "LumaPlayerAudioRender.h"
#include "LumaPlayerAudioTask.h"
#include "LogManager/LogManagerAPI.h"

#include <QAudioDeviceInfo>
#include <QAudioFormat>
#include <QAudioOutput>
#include <QIODevice>
#include <cstring>
#include <vector>

#include <climits>
#include <chrono>
#include <algorithm>

/** 单生产者、单消费者PCM环，游标按设备实际接收的字节数推进。 */
struct LumaPlayerAudioRender::Stream
{
    // 发布后不再修改的音频格式。
    LumaPlayerCoreCAudioFormat format;
    // 此次设备打开的序号。
    uint64_t device;
    // 定长环形缓冲区。
    std::vector<char> pcm;
    // 生产者发布的累计写入字节数。
    std::atomic<uint64_t> written;
    // 消费者已读的累计字节数。
    std::atomic<uint64_t> consumed;
    // 当前设备打开或写入失败。
    std::atomic<bool> failed;

    /** 发布给设备前分配完整缓冲区。 */
    Stream(const LumaPlayerCoreCAudioFormat& value, uint64_t id, size_t capacity) :
        format(value), device(id), pcm(capacity), written(0), consumed(0), failed(false)
    {
    }

    /** 从环形缓冲区复制连续的逻辑字节。 */
    void read(uint64_t position, char* target, size_t count) const
    {
        const size_t at = static_cast<size_t>(position % pcm.size());
        const size_t first = (std::min)(count, pcm.size() - at);
        std::memcpy(target, pcm.data() + at, first);
        std::memcpy(target + first, pcm.data(), count - first);
    }
};

LumaPlayerAudioRender::LumaPlayerAudioRender() :
m_streams(1),
m_nextDevice(0),
m_activeDevice(0),
m_paused(true),
m_devicePaused(true),
m_threadId(0),
m_audioOutput(nullptr),
m_audioDevice(nullptr),
m_volumePercent(100),
m_outputOffset(0)
{
}

LumaPlayerAudioRender::~LumaPlayerAudioRender()
{
    uninit();
}

int32_t LumaPlayerAudioRender::init(int32_t intervalMs)
{
    if (intervalMs <= 0)
    {
        return LumaPlayerCoreCResultInvalidParam;
    }
    if (m_threadId != 0)
    {
        return LumaPlayerCoreCResultSuccess;
    }
    try
    {
        m_task = std::make_shared<LumaPlayerAudioTask>(this, intervalMs);
        m_threadId = CTaskThreadManager::instance().init();
        std::shared_ptr<CTaskThread> thread = CTaskThreadManager::instance().getThreadInterface(m_threadId);
        if (thread == nullptr)
        {
            uninit();
            return LumaPlayerCoreCResultThreadInitFailed;
        }
        if (!thread->tryPostTaskResult(m_task, 1).m_committed)
        {
            uninit();
            return LumaPlayerCoreCResultCommandQueueFailed;
        }
    }
    catch (...)
    {
        uninit();
        return LumaPlayerCoreCResultThreadInitException;
    }
    return LumaPlayerCoreCResultSuccess;
}

void LumaPlayerAudioRender::uninit()
{
    if (m_task != nullptr)
    {
        m_task->stopTask();
    }
    if (m_threadId != 0)
    {
        const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        LOGINFO("Audio thread stopping managerId=%u", m_threadId);
        LumaPlayerHelper::retireTaskThread(m_threadId);
        LOGINFO("Audio thread stopped managerId=%u elapsedMs=%lld", m_threadId,
            static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
        m_threadId = 0;
    }
    m_task.reset();
    closeAudio();
}

bool LumaPlayerAudioRender::resetStream(const LumaPlayerCoreCAudioFormat& format, uint64_t device)
{
    const int alignment = format.m_channels * 2;
    const int64_t frames = (std::max<int64_t>)(1, g_config.m_audioMaxQueue100ns * format.m_sampleRate / 10000000);
    if (frames > INT_MAX / alignment)
    {
        return false;
    }
    std::shared_ptr<Stream> next = std::make_shared<Stream>(format, device, static_cast<size_t>(frames * alignment));
    if (!m_streams.set(0, next))
    {
        return false;
    }
    m_producer.swap(next);
    return true;
}

bool LumaPlayerAudioRender::openAudio(const LumaPlayerCoreCAudioFormat& format)
{
    if (format.m_sampleRate <= 0 || format.m_channels <= 0 || format.m_bitsPerSample != 16 ||
        format.m_channels > INT_MAX / 2 / format.m_sampleRate)
    {
        return false;
    }
    m_paused.store(true);
    if (!resetStream(format, ++m_nextDevice))
    {
        closeAudio();
        return false;
    }
    m_activeDevice.store(m_nextDevice);
    return true;
}

void LumaPlayerAudioRender::closeAudio()
{
    m_activeDevice.store(0);
    m_paused.store(true);
    if (m_producer)
    {
        m_producer->failed.store(true);
        m_streams.tryClear();
        m_producer.reset();
    }
}

void LumaPlayerAudioRender::flushAudio()
{
    if (m_producer && !resetStream(m_producer->format, m_producer->device))
    {
        m_producer->failed.store(true);
    }
}

void LumaPlayerAudioRender::pauseAudio()
{
    m_paused.store(true);
}

void LumaPlayerAudioRender::resumeAudio()
{
    m_paused.store(false);
}

bool LumaPlayerAudioRender::renderAudio(const LumaPlayerCoreCAudioFrame& frame)
{
    std::shared_ptr<Stream> stream = m_producer;
    if (!stream || stream->failed.load() || !frame.m_pcmData || !frame.m_pcmSize ||
        frame.m_format.m_sampleRate != stream->format.m_sampleRate ||
        frame.m_format.m_channels != stream->format.m_channels || frame.m_format.m_bitsPerSample != 16 ||
        frame.m_pcmSize % (stream->format.m_channels * 2) != 0)
    {
        return false;
    }
    const size_t capacity = stream->pcm.size();
    const size_t count = (std::min)(frame.m_pcmSize, capacity);
    const char* data = reinterpret_cast<const char*>(frame.m_pcmData) + (frame.m_pcmSize - count);
    uint64_t write = stream->written.load(std::memory_order_relaxed);
    const uint64_t outstanding = write - stream->consumed.load(std::memory_order_acquire);
    if (outstanding > capacity - count)
    {
        // 在新缓冲区保留最新完整采样，旧缓冲区保留至消费者退出。
        std::shared_ptr<Stream> next = std::make_shared<Stream>(stream->format, stream->device, capacity);
        const size_t keep = capacity - count;
        stream->read(write - keep, next->pcm.data(), keep);
        std::memcpy(next->pcm.data() + keep, data, count);
        next->written.store(capacity);
        if (!m_streams.set(0, next))
        {
            return false;
        }
        m_producer.swap(next);
        return true;
    }
    const size_t at = static_cast<size_t>(write % capacity);
    const size_t first = (std::min)(count, capacity - at);
    std::memcpy(stream->pcm.data() + at, data, first);
    std::memcpy(stream->pcm.data(), data + first, count - first);
    stream->written.store(write + count, std::memory_order_release);
    return true;
}

int64_t LumaPlayerAudioRender::bufferedDuration100ns() const
{
    std::shared_ptr<Stream> stream;
    if (!m_streams.get(0, stream) || !stream)
    {
        return 0;
    }
    const uint64_t read = stream->consumed.load();
    const uint64_t bytes = (std::min<uint64_t>)(stream->written.load() - read, stream->pcm.size());
    return static_cast<int64_t>(bytes / (stream->format.m_channels * 2)) * 10000000 / stream->format.m_sampleRate;
}

void LumaPlayerAudioRender::processAudioQueue()
{
    std::shared_ptr<Stream> stream;
    const uint64_t active = m_activeDevice.load();
    if (active && (!m_streams.get(0, stream) || !stream || stream->device != active))
    {
        return;
    }
    const bool changed = stream != m_consumer;
    const bool openDevice = changed && stream && (!m_consumer || m_consumer->device != stream->device || !m_audioOutput || !m_audioDevice);
    const bool closeDevice = changed && !stream;
    const bool flushDevice = changed && stream && !openDevice;
    const bool shouldPauseAudio = m_paused.load();
    const bool applyPlaybackState = changed || shouldPauseAudio != m_devicePaused;
    m_consumer = stream;
    m_devicePaused = shouldPauseAudio;
    LumaPlayerCoreCAudioFormat format = {};
    if (stream)
    {
        format = stream->format;
    }
    if (closeDevice || openDevice)
    {
        m_outputData.clear();
        m_outputOffset = 0;
        if (m_audioOutput != nullptr)
        {
            m_audioOutput->stop();
            delete m_audioOutput;
            m_audioOutput = nullptr;
            m_audioDevice = nullptr;
        }
    }
    if (closeDevice && !openDevice)
    {
        LOGINFO("Audio output closed in audio thread");
        return;
    }
    if (openDevice && format.m_sampleRate > 0 && format.m_channels > 0 &&
        format.m_bitsPerSample > 0 && format.m_bitsPerSample % 8 == 0)
    {
        QAudioFormat qtFormat;
        qtFormat.setCodec("audio/pcm");
        qtFormat.setSampleRate(format.m_sampleRate);
        qtFormat.setChannelCount(format.m_channels);
        qtFormat.setSampleSize(format.m_bitsPerSample);
        qtFormat.setByteOrder(QAudioFormat::LittleEndian);
        qtFormat.setSampleType(QAudioFormat::SignedInt);
        QAudioDeviceInfo deviceInfo = QAudioDeviceInfo::defaultOutputDevice();
        if (!deviceInfo.isFormatSupported(qtFormat))
        {
            LOGINFO("Audio device does not support PCM format, sampleRate=%d, channels=%d, bits=%d", qtFormat.sampleRate(), qtFormat.channelCount(), qtFormat.sampleSize());
            stream->failed.store(true);
            return;
        }
        m_audioOutput = new (std::nothrow) QAudioOutput(deviceInfo, qtFormat);
        if (m_audioOutput != nullptr)
        {
            int32_t bytesPerSecond = format.m_sampleRate * format.m_channels * (format.m_bitsPerSample / 8);
            int32_t bufferSize = bytesPerSecond / 10;
            if (bufferSize < 4096)
            {
                bufferSize = 4096;
            }
            m_audioOutput->setBufferSize(bufferSize);
            m_audioDevice = m_audioOutput->start();
            if (m_audioDevice == nullptr)
            {
                stream->failed.store(true);
            }
            LOGINFO("Audio output opened, sampleRate=%d, channels=%d, bits=%d, bufferBytes=%d, deviceReady=%d", format.m_sampleRate, format.m_channels, format.m_bitsPerSample, bufferSize, m_audioDevice != nullptr ? 1 : 0);
        }
        else
        {
            LOGINFO("Audio output allocation failed");
            stream->failed.store(true);
        }
    }
    if (flushDevice && m_audioOutput != nullptr)
    {
        m_outputData.clear();
        m_outputOffset = 0;
        m_audioOutput->reset();
        m_audioDevice = m_audioOutput->start();
        if (m_audioDevice == nullptr)
        {
            stream->failed.store(true);
        }

        LOGINFO("Audio output flushed, deviceReady=%d", m_audioDevice != nullptr ? 1 : 0);
    }
    if (applyPlaybackState && m_audioOutput != nullptr)
    {
        if (shouldPauseAudio)
        {
            m_audioOutput->suspend();
        }
        else
        {
            m_audioOutput->resume();
        }
        LOGINFO("Audio playback state applied, paused=%d, qtState=%d, qtError=%d", shouldPauseAudio ? 1 : 0, static_cast<int>(m_audioOutput->state()), static_cast<int>(m_audioOutput->error()));
    }
    if (!stream || stream->failed.load() || m_audioOutput == nullptr || m_audioDevice == nullptr || shouldPauseAudio)
    {
        return;
    }

    for (int32_t writeIndex = 0; writeIndex < 4; ++writeIndex)
    {
        qint64 bytesFree = m_audioOutput->bytesFree();
        if (bytesFree <= 0)
        {
            break;
        }
        const uint64_t read = stream->consumed.load(std::memory_order_relaxed);
        if (m_outputOffset == m_outputData.size())
        {
            const uint64_t available = stream->written.load(std::memory_order_acquire) - read;
            const int alignment = format.m_channels * 2;
            int count = static_cast<int>((std::min<uint64_t>)(available, bytesFree));
            count -= count % alignment;
            if (!count)
            {
                break;
            }
            m_outputData.resize(count);
            stream->read(read, m_outputData.data(), count);
            applyVolume(m_outputData, m_volumePercent.load());
            m_outputOffset = 0;
        }
        const qint64 writeSize = (std::min<qint64>)(bytesFree, m_outputData.size() - m_outputOffset);
        const qint64 writtenBytes = m_audioDevice->write(m_outputData.constData() + m_outputOffset, writeSize);
        if (writtenBytes <= 0)
        {
            if (writtenBytes < 0)
            {
                stream->failed.store(true);
                LOGINFO("Audio write failed, qtState=%d, qtError=%d", static_cast<int>(m_audioOutput->state()), static_cast<int>(m_audioOutput->error()));
            }
            break;
        }
        m_outputOffset += static_cast<int>(writtenBytes);
        stream->consumed.store(read + writtenBytes, std::memory_order_release);
    }
}

void LumaPlayerAudioRender::shutdownInAudioThread()
{
    m_outputData.clear();
    m_outputOffset = 0;
    if (m_audioOutput != nullptr)
    {
        m_audioOutput->stop();
        delete m_audioOutput;
        m_audioOutput = nullptr;
        m_audioDevice = nullptr;
    }
    m_consumer.reset();
}

bool LumaPlayerAudioRender::setVolumePercent(int32_t percent)
{
    if (percent < 0 || percent > g_config.m_maxZoomPercent)
    {
        return false;
    }
    m_volumePercent.store(percent);
    return true;
}

void LumaPlayerAudioRender::applyVolume(QByteArray& data, int32_t percent)
{
    if (percent == 100 || percent < 0 || data.size() % 2 != 0)
    {
        return;
    }
    unsigned char* bytes = reinterpret_cast<unsigned char*>(data.data());
    for (int32_t index = 0; index < data.size(); index += 2)
    {
        const int32_t word = bytes[index] | (static_cast<int32_t>(bytes[index + 1]) << 8);
        const int32_t sample = word >= 32768 ? word - 65536 : word;
        const int64_t scaled = static_cast<int64_t>(sample) * percent / 100;
        const int32_t limited = static_cast<int32_t>((std::max<int64_t>)(-32768, (std::min<int64_t>)(32767, scaled)));
        const uint32_t encoded = static_cast<uint32_t>(limited) & 0xffff;
        bytes[index] = static_cast<unsigned char>(encoded & 0xff);
        bytes[index + 1] = static_cast<unsigned char>(encoded >> 8);
    }
}
