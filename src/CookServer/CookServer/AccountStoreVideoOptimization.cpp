#include "AccountStore.h"
#include "CookResourcePaths.h"
#include "CookApiService.h"
#include "CookServerHelper.h"

std::vector<std::string> AccountStore::videoOptimizationSources(std::string& after)
{
    loadIfNeededNoLock();
    syncResourceVideosNoLock(false);
    std::vector<std::string> sources;
    auto video = after.empty() ? m_videos.begin() : m_videos.upper_bound(after);
    size_t examined = 0;
    for (; video != m_videos.end() && examined < 64; ++video, ++examined)
    {
        after = video->first;
        if (video->second.m_mediaType == "video" && video->second.m_status != "deleted")
        {
            sources.push_back(CookServerHelper::textToJsonUtf8(CookResourcePaths::mediaPath(video->second.m_filePath)));
        }
    }
    if (video == m_videos.end()) after.clear();
    return sources;
}

std::vector<std::string> CookApiService::videoOptimizationSources(std::string& after)
{
    return m_accountStore.call([&](AccountStore& store) { return store.videoOptimizationSources(after); });
}