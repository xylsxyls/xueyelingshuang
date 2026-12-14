#include "CookVideoOptimization.h"
#include "CookVideoOptimizationTask.h"
#include "CookVideoOptimizationFiles.h"
#include "CookApiService.h"
#include "CookResourcePaths.h"
#include "CStringManager/CStringManagerAPI.h"
#include "CookStorageService.h"
#include "CookServerHelper.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <algorithm>
#include <ctime>
#include <sstream>

CookVideoOptimizationEntry::CookVideoOptimizationEntry() :
m_bytes(0), m_stamp(0), m_outputBytes(0), m_progress(0), m_retryAt(0)
{
}

CookVideoOptimization& CookVideoOptimization::instance()
{
    static CookVideoOptimization s_manager;
    return s_manager;
}

CookVideoOptimization::CookVideoOptimization() :
m_stopping(true), m_api(nullptr), m_scanThread(0), m_workerThread(0), m_active(false)
{
}

CookVideoOptimization::~CookVideoOptimization()
{
    stop();
}

bool CookVideoOptimization::start(CookApiService* api)
{
    if (!g_config.m_videoOptimizeEnabled)
    {
        return true;
    }
    if (api == nullptr || m_workerThread != 0)
    {
        return false;
    }
    if (!m_owner.start()) return false;
    m_root = CSystem::canonicalPathUtf8(CookServerHelper::textToJsonUtf8(g_config.m_resourceRootPath), true);
    m_directory = CSystem::joinPath(m_root, "data/video-playback");
    if (m_root.empty() || !CSystem::createDirectoriesUtf8(m_directory))
    {
        return false;
    }
    m_directory = CSystem::canonicalPathUtf8(m_directory, true);
    std::ostringstream profile;
    profile << "cook-h264-aac-v1|" << g_config.m_videoOptimizeMaxEdge << '|' << g_config.m_videoOptimizeShortEdge << '|'
        << g_config.m_videoOptimizeFrameRate << '|' << g_config.m_videoOptimizeVideoKbps << '|'
        << g_config.m_videoOptimizeMaxKbps << '|' << g_config.m_videoOptimizeAudioKbps << '|'
        << g_config.m_videoOptimizeKeyFrameSeconds;
    m_profile = CookVideoOptimizationFiles::hash(profile.str());
    m_scanCursor.clear();
    m_api = api;
    m_stopping.store(false);
    try
    {
        m_workerThread = CTaskThreadManager::instance().init();
        m_scanThread = CTaskThreadManager::instance().init();
        const auto scan = CTaskThreadManager::instance().getThreadInterface(m_scanThread);
        if (m_workerThread == 0 || !scan || !scan->tryPostTask(std::shared_ptr<CTask>(new CookVideoOptimizationScanTask), 1))
        {
            stop();
            return false;
        }
    }
    catch (...)
    {
        stop();
        return false;
    }
    LOGINFO("Video optimization started workers=1 fps=%d videoKbps=%d maxKbps=%d audioKbps=%d", g_config.m_videoOptimizeFrameRate,
        g_config.m_videoOptimizeVideoKbps, g_config.m_videoOptimizeMaxKbps, g_config.m_videoOptimizeAudioKbps);
    return true;
}

void CookVideoOptimization::stop()
{
    m_stopping.store(true);
    m_wake.signal();
    if (m_scanThread != 0)
    {
        CTaskThreadManager::instance().uninit(m_scanThread);
        m_scanThread = 0;
    }
    if (m_workerThread != 0)
    {
        CTaskThreadManager::instance().uninit(m_workerThread);
        m_workerThread = 0;
    }
    m_owner.stop();
    m_queue.clear();
    m_entries.clear();
    m_active = false;
    m_api = nullptr;
}

CookVideoOptimizationEntry CookVideoOptimization::request(const std::string& source, bool urgent)
{
    CookVideoOptimizationEntry rejected;
    rejected.m_state = "unavailable";
    rejected.m_message = "视频处理服务尚未就绪";
    if (m_stopping.load())
    {
        return rejected;
    }
    const std::string path = CSystem::canonicalPathUtf8(source, true);
    uint64_t bytes = 0, stamp = 0;
    if (path.empty() || path.size() > 4096 || path.size() <= m_root.size() ||
        path.compare(0, m_root.size(), m_root) != 0 || (path[m_root.size()] != '/' && path[m_root.size()] != '\\') ||
        !CSystem::fileStampUtf8(path, &bytes, &stamp) || bytes == 0 || bytes > UINT64_C(2147483647))
    {
        rejected.m_state = "failed";
        rejected.m_message = "视频源文件不可用或超过处理限制";
        return rejected;
    }
    return m_owner.run([&]() -> CookVideoOptimizationEntry {
        std::shared_ptr<CookVideoOptimizationEntry> entry;
        {

            const auto found = m_entries.find(path);
            if (found != m_entries.end() && found->second->m_state == "ready") entry = found->second;
        }
        if (entry)
        {
            uint64_t outputBytes = 0, outputStamp = 0;
            if (!CSystem::fileStampUtf8(entry->m_output, &outputBytes, &outputStamp) || outputBytes != entry->m_outputBytes)
            {

                entry->m_state = "failed";
                entry->m_retryAt = 0;
            }
            entry.reset();
        }
        {

            const auto found = m_entries.find(path);
            if (found != m_entries.end() && found->second->m_bytes == bytes && found->second->m_stamp == stamp &&
                (found->second->m_state != "failed" || found->second->m_retryAt > static_cast<int64_t>(std::time(nullptr))))
            {
                entry = found->second;
                if (urgent && entry->m_state == "queued")
                {
                    const auto position = std::find(m_queue.begin(), m_queue.end(), entry);
                    if (position != m_queue.end())
                    {
                        m_queue.erase(position);
                        m_queue.push_front(entry);
                    }
                }
            }
            else
            {
                if (m_entries.size() >= 4096 && found == m_entries.end())
                {
                    // Bound metadata without permanently rejecting new uploads.
                    // Pending work cannot be evicted; finished files and MySQL
                    // records remain available for subsequent revalidation.
                    for (auto old = m_entries.begin(); old != m_entries.end(); ++old)
                    {
                        if (old->second->m_state == "ready" || old->second->m_state == "failed")
                        {
                            m_entries.erase(old);
                            break;
                        }
                    }
                }
                if (m_stopping.load() || m_queue.size() >= static_cast<size_t>(g_config.m_videoOptimizeQueueLimit) ||
                    (m_entries.size() >= 4096 && found == m_entries.end()))
                {
                    rejected.m_state = "busy";
                    rejected.m_message = "视频正在排队，请稍后重试";
                    return rejected;
                }
                entry.reset(new CookVideoOptimizationEntry);
                entry->m_source = path;
                entry->m_bytes = bytes;
                entry->m_stamp = stamp;
                std::ostringstream identity;
                identity << path << '|' << bytes << '|' << stamp << '|' << m_profile;
                entry->m_key = CookVideoOptimizationFiles::hash(identity.str());
                entry->m_state = "queued";
                m_entries[path] = entry;
                if (urgent)
                {
                    m_queue.push_front(entry);
                }
                else
                {
                    m_queue.push_back(entry);
                }
            }
        }
        dispatch();

        return *entry;
    });
}

void CookVideoOptimization::dispatch()
{
    if (!m_owner.current()) { m_owner.run([&] { dispatch(); }); return; }
    if (m_active || m_stopping.load() || m_queue.empty())
    {
        return;
    }
    const auto thread = CTaskThreadManager::instance().getThreadInterface(m_workerThread);
    const auto entry = m_queue.front();
    if (!thread)
    {
        return;
    }
    const std::shared_ptr<CTask> task(new CookVideoOptimizationTask(entry));
    if (thread->tryPostTask(task, 1))
    {
        m_queue.pop_front();
        m_active = true;
    }
}

void CookVideoOptimization::scan(const std::atomic<bool>& exit)
{
    const std::vector<VideoInfo> sources = m_api->videoOptimizationSources(m_scanCursor);
    for (size_t index = 0; index < sources.size() && !exit.load() && !m_stopping.load(); ++index)
    {
        const VideoInfo& video = sources[index];
        const std::string path = CookResourcePaths::mediaPath(video.m_filePath);
        const auto state = request(CookServerHelper::textToJsonUtf8(path), false);
        if (CSystem::isPathWithin(path, CookResourcePaths::path(g_config.m_videoResourceDirectoryName)) ||
            CSystem::isPathWithin(path, CookResourcePaths::path(g_config.m_videoStorageDirectoryName)))
            m_api->warmVideoMedia(video, path, state.m_state == "ready" ? CStringManager::Utf8ToAnsi(state.m_output) : "", exit);
    }
}

void CookVideoOptimization::progress(const std::shared_ptr<CookVideoOptimizationEntry>& entry, int32_t percent)
{
    m_owner.run([&] { entry->m_progress = percent; });
}

bool CookVideoOptimization::persist(const std::shared_ptr<CookVideoOptimizationEntry>& entry, const std::string& state)
{
    const auto value = m_owner.run([&] { return *entry; });
    RapidJsonDocument document;
    document.addString("state", state.empty() ? value.m_state : state);
    document.addString("source", value.m_source);
    document.addString("profile", m_profile);
    document.addString("contentKey", value.m_contentKey);
    document.addString("outputBytes", std::to_string(value.m_outputBytes));
    document.addString("sourceBytes", std::to_string(value.m_bytes));
    document.addString("stamp", std::to_string(value.m_stamp));
    CookServerHelper::addString(document, "message", value.m_message);
    document.addInt("progress", value.m_progress);
    document.addString("retryAt", std::to_string(value.m_retryAt));
    const std::string record = document.toString();
    bool success = CookStorageService::instance().saveVideoOptimization(value.m_key, record);
    if (success && !value.m_contentKey.empty() && state == "ready")
    {
        success = CookStorageService::instance().saveVideoOptimization(value.m_contentKey, record);
    }
    return success;
}

void CookVideoOptimization::finish(const std::shared_ptr<CookVideoOptimizationEntry>& entry,
    const std::string& state, const std::string& message, int64_t retryAt)
{
    m_owner.run([&] {
        entry->m_state = state;
        entry->m_message = message;
        entry->m_retryAt = state == "failed" ? (retryAt > 0 ? retryAt : static_cast<int64_t>(std::time(nullptr)) + 300) : 0;
        if (state == "ready")
        {
            entry->m_progress = 100;
        }
    });
    if (state == "failed" && retryAt == 0 && !persist(entry))
    {
        LOGERROR("Video optimization failure state could not be saved key=%s", entry->m_key.c_str());
    }
    m_owner.run([&] { m_active = false; dispatch(); });
    if (state == "ready") m_wake.signal();
}
