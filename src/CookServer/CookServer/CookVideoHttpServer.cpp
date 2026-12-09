#include "CookVideoHttpServer.h"
#include "Config.h"
#include "CookMediaDiagnostics.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <chrono>
#include <uv.h>

/** 连接超时使用单调毫秒
@return 当前毫秒
*/
static uint64_t VideoHttpNow()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

CookVideoHttpQueue::CookVideoHttpQueue() : m_stop(false), m_active(0), m_authority(nullptr)
{
}

CookVideoHttpWorker::CookVideoHttpWorker(CookVideoHttpQueue& queue, const std::shared_ptr<CookVideoHttpStream>& stream) :
m_queue(queue), m_stream(stream), m_exit(false)
{
}

void CookVideoHttpWorker::doTask()
{
    try
    {
        if (m_exit.load() || m_queue.m_stop.load() || m_stream->m_cancelled.load())
        {
            if (m_stream->m_file != -1)
            {
                CSystem::closeFileHandle(&m_stream->m_file);
            }
        }
        else if (!m_stream->m_prepared)
        {
            CookVideoHttpProtocol::prepare(*m_stream, m_queue.m_directory, m_queue.m_root, m_queue.m_authority);
            if (m_stream->m_prepared && m_stream->m_remaining && !m_stream->m_cancelled.load())
            {
                CookVideoHttpProtocol::read(*m_stream, true);
            }
        }
        else
        {
            CookVideoHttpProtocol::read(*m_stream);
        }
    }
    catch (...)
    {
        m_stream->m_abort = true;
        LOGERROR("Cook media HTTP disk Task failed");
    }
    m_stream->m_diskReady.store(true, std::memory_order_release);
    m_queue.m_active.fetch_sub(1);
}

void CookVideoHttpWorker::stopTask()
{
    m_exit.store(true);
    m_stream->m_cancelled.store(true);
}

CookVideoHttpServer::CookVideoHttpServer(CookVideoHttpAuthority* authority) : m_eventBytes(0), m_nextWorker(0), m_failed(false)
{
    m_queue.m_authority = authority;
}

CookVideoHttpServer::~CookVideoHttpServer()
{
    m_queue.m_stop.store(true);
    m_channel.shutdown();
    for (const auto& item : m_streams)
    {
        item.second->m_cancelled.store(true);
        item.second->m_writing = false;
    }
    // 已停止接收，有限块没有依赖网络回调的等待；回收阶段不再分配新的清理Task。
    for (uint32_t thread : m_threads)
    {
        CTaskThreadManager::instance().waitForEnd(thread);
    }
    for (const auto& stream : m_streams)
    {
        if (stream.second->m_file != -1)
        {
            CSystem::closeFileHandle(&stream.second->m_file);
        }
    }

}

bool CookVideoHttpServer::start(const std::string& directory, std::string& error)
{
    m_queue.m_directory = directory;
    m_queue.m_root = g_config.m_resourceRootPath;
    try
    {
        m_threads.reserve(static_cast<size_t>(g_config.m_videoHttpWorkers));
        for (int32_t index = 0; index < g_config.m_videoHttpWorkers; ++index)
        {
            const uint32_t thread = CTaskThreadManager::instance().init();
            if (!thread)
            {
                error = "cannot start disk worker " + std::to_string(index + 1);
                return false;
            }
            m_threads.push_back(thread);
        }
        int32_t code = m_channel.configureReadBuffer(static_cast<uint32_t>(g_config.m_videoHttpHeaderBytes));
        if (code != 0)
        {
            error = std::string("configure HTTP header buffer: ") + uv_err_name(code);
            return false;
        }
        LibuvChannelWritePoolConfig writes;
        writes.m_maximumWriteBytes = static_cast<uint32_t>(g_config.m_videoHttpChunkBytes);
        code = m_channel.configureWritePool(writes);
        if (code != 0)
        {
            error = std::string("configure HTTP write pool: ") + uv_err_name(code) + " (" + std::to_string(code) + ")";
            return false;
        }
        code = m_channel.listen(g_config.m_videoHttpListenHost.c_str(), g_config.m_videoHttpPort, this,
            static_cast<uint32_t>(g_config.m_videoHttpMaxConnections));
        if (code != 0)
        {
            error = "listen " + g_config.m_videoHttpListenHost + ":" + std::to_string(g_config.m_videoHttpPort) +
                ": " + uv_err_name(code) + " (" + std::to_string(code) + ")";
            return false;
        }
        return true;
    }
    catch (...)
    {
        error = "HTTP network initialization threw an exception";
        return false;
    }
}

void CookVideoHttpServer::enqueue(const std::shared_ptr<CookVideoHttpStream>& stream)
{
    if (stream->m_queued || stream->m_writing || m_threads.empty())
    {
        return;
    }
    const auto thread = CTaskThreadManager::instance().getThreadInterface(m_threads[m_nextWorker++ % m_threads.size()]);
    if (!thread)
    {
        m_failed = true;
        return;
    }
    const std::shared_ptr<CookVideoHttpWorker> task(new CookVideoHttpWorker(m_queue, stream));
    m_pendingDisk.push_back(stream);
    stream->m_queued = true;
    m_queue.m_active.fetch_add(1);
    try
    {
        if (!thread->tryPostTask(task, 1, true, false))
        {
            m_pendingDisk.pop_back();
            stream->m_queued = false;
            m_queue.m_active.fetch_sub(1);
            stream->m_cancelled.store(true);
            // Rejected work has no completion callback. Close now instead of
            // leaving a cancelled stream that the idle scan will never close.
            m_channel.close(stream->m_peer);
        }
    }
    catch (...)
    {
        m_pendingDisk.pop_back();
        stream->m_queued = false;
        m_queue.m_active.fetch_sub(1);
        m_failed = true;
    }
}

void CookVideoHttpServer::poll()
{
    m_channel.poll();
    while (!m_events.empty())
    {
        CookVideoHttpEvent input = std::move(m_events.front());
        m_events.pop_front();
        m_eventBytes -= input.m_data.size();
        acceptEvent(input);
    }
    std::deque<std::shared_ptr<CookVideoHttpStream>> output;
    output.swap(m_retryWrites);
    for (size_t i = 0; i < m_pendingDisk.size();)
    {
        if (!m_pendingDisk[i]->m_diskReady.load(std::memory_order_acquire))
        {
            ++i;
            continue;
        }
        m_pendingDisk[i]->m_diskReady.store(false, std::memory_order_relaxed);
        output.push_back(m_pendingDisk[i]);
        m_pendingDisk[i] = m_pendingDisk.back();
        m_pendingDisk.pop_back();
    }
    for (const auto& stream : output)
    {
        stream->m_queued = false;
        if (stream->m_cancelled.load())
        {
            if (stream->m_file != -1)
            {
                enqueue(stream);
            }
            continue;
        }
        if (stream->m_abort || stream->m_output.empty())
        {
            m_channel.close(stream->m_peer);
            continue;
        }
        const int32_t result = m_channel.post(stream->m_peer, stream->m_output.data(), static_cast<uint32_t>(stream->m_output.size()));
        if (LibuvChannel::isBackpressure(result))
        {
            stream->m_queued = true;
            m_retryWrites.push_back(stream);
            continue;
        }
        if (result != 0)
        {
            CookMediaDiagnostics::instance().m_writeFailures.fetch_add(1);
            m_channel.close(stream->m_peer);
            continue;
        }
        stream->m_writeBytes = static_cast<uint32_t>(stream->m_output.size());
        stream->m_output.clear();
        stream->m_writing = true;
        stream->m_lastProgress = VideoHttpNow();
    }
    const uint64_t now = VideoHttpNow();
    CookMediaDiagnostics::instance().sample(now);
    for (const auto& entry : m_streams)
    {
        if (now - entry.second->m_lastProgress >= static_cast<uint64_t>(g_config.m_videoHttpIdleMilliseconds) &&
            !entry.second->m_cancelled.exchange(true))
        {
            CookMediaDiagnostics::instance().m_idleCloses.fetch_add(1);
            LOGINFO("Cook media HTTP idle close peer=%llu sentBytes=%llu queued=%d writing=%d idleMs=%llu",
                entry.first, entry.second->m_sentBytes, entry.second->m_queued ? 1 : 0,
                entry.second->m_writing ? 1 : 0, now - entry.second->m_lastProgress);
            m_channel.close(entry.first);
        }
    }
    if (m_queue.m_stop.load())
    {
        m_failed = true;
    }
}

uint32_t CookVideoHttpServer::port() const
{
    return m_channel.localPort();
}

bool CookVideoHttpServer::failed() const
{
    return m_failed;
}

void CookVideoHttpServer::event(int32_t kind, uint64_t peer, const uint8_t* data, uint32_t size, int32_t reason)
{
    try
    {
        const size_t byteLimit = static_cast<size_t>(g_config.m_videoHttpMaxConnections) * g_config.m_videoHttpHeaderBytes;
        if (m_events.size() >= static_cast<size_t>(g_config.m_videoHttpMaxConnections) * 4 + 16 ||
            size > byteLimit - m_eventBytes) { m_failed = true; return; }
        CookVideoHttpEvent input;
        input.m_kind = kind;
        input.m_reason = reason;
        input.m_peer = peer;
        input.m_invalid = size > static_cast<uint32_t>(g_config.m_videoHttpHeaderBytes);
        if (size && !input.m_invalid)
        {
            input.m_data.assign(reinterpret_cast<const char*>(data), size);
        }
        m_events.push_back(std::move(input));
        m_eventBytes += m_events.back().m_data.size();
    }
    catch (...)
    {
        m_failed = true;
    }
}

void CookVideoHttpServer::acceptEvent(const CookVideoHttpEvent& input)
{
    if (input.m_kind == 0)
    {
        std::shared_ptr<CookVideoHttpStream> stream(new CookVideoHttpStream());
        stream->m_peer = input.m_peer;
        stream->m_lastProgress = VideoHttpNow();
        m_streams[input.m_peer] = stream;
        CookMediaDiagnostics::instance().m_connections.fetch_add(1);
        return;
    }
    const auto found = m_streams.find(input.m_peer);
    if (found == m_streams.end())
    {
        return;
    }
    const auto stream = found->second;
    if (input.m_kind == 3)
    {
        CookMediaDiagnostics::instance().m_connections.fetch_sub(1);
        LOGINFO("Cook media HTTP closed peer=%llu reason=%d sentBytes=%llu", input.m_peer, input.m_reason, stream->m_sentBytes);
        stream->m_cancelled.store(true);
        stream->m_writing = false;
        if (!stream->m_queued && stream->m_file != -1)
        {
            enqueue(stream);
        }
        m_streams.erase(found);
        return;
    }
    if (input.m_kind == 2)
    {
        stream->m_sentBytes += stream->m_writeBytes;
        CookMediaDiagnostics::instance().m_bytes.fetch_add(stream->m_writeBytes);
        stream->m_writeBytes = 0;
        stream->m_writing = false;
        stream->m_lastProgress = VideoHttpNow();
        if (!stream->m_remaining)
        {
            m_channel.close(input.m_peer);
        }
        else
        {
            enqueue(stream);
        }
        return;
    }
    if (stream->m_queued || stream->m_prepared)
    {
        return;
    }
    if (input.m_invalid || stream->m_request.size() + input.m_data.size() > static_cast<size_t>(g_config.m_videoHttpHeaderBytes))
    { m_channel.close(input.m_peer); return; }
    stream->m_request += input.m_data;
    const size_t end = stream->m_request.find("\r\n\r\n");
    if (end == std::string::npos)
    {
        m_channel.pauseRead(input.m_peer, false);
        return;
    }
    if (end + 4 != stream->m_request.size() || stream->m_request.find('\0') != std::string::npos)
    { m_channel.close(input.m_peer); return; }
    m_channel.pauseRead(input.m_peer, true);
    enqueue(stream);
}

void CookVideoHttpServer::onConnected(uint64_t peer)
{
    event(0, peer);
}

void CookVideoHttpServer::onData(uint64_t peer, const uint8_t* data, uint32_t size)
{
    event(1, peer, data, size);
    // 只做接收背压：协议Task处理副本后才恢复，不能无界积累后续块。
    m_channel.pauseRead(peer, true);
}

void CookVideoHttpServer::onWritable(uint64_t peer)
{
    event(2, peer);
}

void CookVideoHttpServer::onClosed(uint64_t peer, int32_t reason)
{
    event(3, peer, nullptr, 0, reason);
}
