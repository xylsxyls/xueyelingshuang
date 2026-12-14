#include "CookMediaTickets.h"
#include "CookMediaLease.h"
#include <algorithm>
#include "NetInterface/NetInterfaceAPI.h"
#include "Config.h"
#include "CookServerHelper.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include <map>
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include <atomic>
#include <limits>
#include <vector>
#include <ctime>

struct CookTicket
{
    std::string token;
    std::string key;
    int64_t expires;
};
typedef LockFreeHashMap<std::string, CookTicket> TicketTable;
static TicketTable s_byKey(1024);
static TicketTable s_byToken(1024);
static std::atomic<int64_t> s_nextSweep(0);
static std::atomic<int> s_ticketCount(0);
// The host sets the directory at startup and drains all issuers before uninit.
static std::string s_videoTicketDirectory;
static std::atomic<bool> s_videoAuthorizationAvailable(false);

static void sweepTickets(int64_t now)
{
    std::vector<std::string> expired;
    s_byToken.forEach([&](const std::string& token, const CookTicket& value) {
        if (value.expires <= now) expired.push_back(token);
    });
    for (const auto& token : expired)
    {
        TicketTable::Snapshot retired;
        if (!s_byToken.take(token, retired).m_committed) continue;
        TicketTable::Snapshot current;
        if (s_byKey.find(retired.m_value->key, current).m_status == LockFreeHashMapOk && current.m_value->token == token)
            s_byKey.eraseIf(retired.m_value->key, current.m_version);
        CSystem::deleteFile(CStringManager::Utf8ToUnicode(CSystem::joinPath(s_videoTicketDirectory, token + ".json")));
        --s_ticketCount;
    }
}

struct CookTicketReservation
{
    CookTicketReservation() : count(++s_ticketCount), committed(false) {}
    ~CookTicketReservation() { if (!committed) --s_ticketCount; }
    int count;
    bool committed;
};

/** 生成不可猜测且适合路径的能力名，不输出日志 */
static std::string VideoHttpRandom()
{
    uint8_t bytes[32];
    if (NetInterface::entropyBytes(CSystem::secureRandomBytesCallback, nullptr, bytes, sizeof(bytes)) != NI_OK) return "";
    const char* hex = "0123456789abcdef";
    std::string result;
    for (uint8_t value : bytes) { result += hex[value >> 4]; result += hex[value & 15]; }
    return result;
}

void CookMediaTickets::init(const std::string& directory, bool authorizationAvailable)
{
    if (s_videoTicketDirectory != directory) s_videoTicketDirectory = directory;
    s_nextSweep.store(0);
    s_videoAuthorizationAvailable = authorizationAvailable;
}

void CookMediaTickets::uninit()
{
    s_videoAuthorizationAvailable.store(false);
    sweepTickets((std::numeric_limits<int64_t>::max)());
    s_byKey.clear();
    s_videoTicketDirectory.clear();
    s_videoAuthorizationAvailable = false;
}

void CookMediaTickets::collectExpired()
{
    if (!s_ticketCount.load()) return;
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    int64_t next = s_nextSweep.load();
    if (now >= next && s_nextSweep.compare_exchange_strong(next, now + 1)) sweepTickets(now);
}

bool CookMediaTickets::issue(const std::string& source, const std::string& version, const std::string& viewer,
                         std::string& url, std::string& message, int32_t* expiresIn,
    const std::string& grant, const std::string& resource, bool refresh, int32_t lifetimeSeconds)
{
    return issueMedia(source, version, viewer, "", url, message, expiresIn, grant, resource, refresh, lifetimeSeconds);
}

std::string CookMediaTickets::audioUrl(const std::string& path, const std::string& key, const std::string& format, const std::string& grant)
{
    if (format != "wav" && format != "mp3") return "";
    std::string url;
    std::string message;
    return issueMedia(path, key, "", format, url, message, nullptr, grant, key, false, 0) ? url : "";
}

bool CookMediaTickets::issueImage(const std::string& path, const std::string& version, const std::string& format,
    const std::string& grant, const std::string& resource, std::string& url, std::string& message, int32_t& expiresIn)
{
    if (format != "jpg" && format != "png")
    {
        message = "Unsupported image format";
        return false;
    }
    return issueMedia(path, version, "", format, url, message, &expiresIn, grant, resource, false, g_config.m_videoHttpImageTicketSeconds);
}

bool CookMediaTickets::issueMedia(const std::string& source, const std::string& version, const std::string& viewer,
    const std::string& audioFormat, std::string& url, std::string& message, int32_t* expiresIn,
    const std::string& grant, const std::string& resource, bool refresh, int32_t lifetimeSeconds)
{
    url.clear();
    message.clear();
    if (expiresIn != nullptr)
    {
        *expiresIn = 0;
    }
    if (!s_videoAuthorizationAvailable)
    {
        message = "媒体授权服务暂不可用，请稍后重试";
        return false;
    }
    if (s_videoTicketDirectory.empty()) { message = "视频服务尚未就绪"; return false; }
    const std::string path = CSystem::canonicalPathUtf8(source, true);
    const std::string root = CSystem::canonicalPathUtf8(CookServerHelper::textToJsonUtf8(g_config.m_resourceRootPath), true);
    if (path.empty() || root.empty() || path.compare(0, root.size() + 1, root + "/") != 0)
    {
        // canonicalPathUtf8 uses the native separator on Windows.
        if (path.empty() || root.empty() || path.compare(0, root.size() + 1, root + "\\") != 0)
        { message = "视频资源路径无效"; return false; }
    }
    std::string base = g_config.m_videoHttpPublicBaseUrl;
    if (base.empty()) base = "http://" + g_config.m_serverPublicIp + ":" + CStringManager::toStringInt64(g_config.m_videoHttpPort);
    while (!base.empty() && base.back() == '/') base.pop_back();
    if ((base.compare(0, 7, "http://") != 0 && base.compare(0, 8, "https://") != 0) || base.find_first_of("\r\n\t ?#\\") != std::string::npos)
    { message = "VideoHttp.PublicBaseUrl配置无效"; return false; }
    const int32_t lifetime = lifetimeSeconds > 0 ?
        (std::min)(lifetimeSeconds, g_config.m_videoHttpTicketSeconds) : g_config.m_videoHttpTicketSeconds;
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    int64_t cutoff = 0;
    uint64_t bytes = 0, stamp = 0;
    RapidJsonDocument identity;
    if (!CookMediaLease::deadline(grant, now, lifetime, cutoff) || !identity.parse(grant) ||
        resource.empty() || resource.size() > 256 || !CSystem::plainFileUtf8(path) || !CSystem::fileStampUtf8(path, &bytes, &stamp) || !bytes)
    { message = "当前媒体权限未核实或已过期，请重新申请"; return false; }
    if (!viewer.empty() && identity.getStringOrDefault("uid", "") != viewer)
    { message = "媒体归属不匹配"; return false; }
    const std::string key = path + "|" + version + "|" + identity.getStringOrDefault("uid", "") + "|" +
        identity.getStringOrDefault("generation", "") + "|" + resource + "|" + std::to_string(stamp) + "|" + audioFormat + "|" + std::to_string(lifetime);
    TicketTable::Snapshot cached;
    CookTicket selected;
    if (!refresh && s_byKey.find(key, cached).m_status == LockFreeHashMapOk &&
        cached.m_value->expires <= cutoff && cached.m_value->expires - now >= (std::min)(60, lifetime / 2))
    {
        selected = *cached.m_value;
    }
    else
    {
        CookTicketReservation reservation;
        if (reservation.count > g_config.m_videoHttpMaxTickets)
        { message = "视频地址容量已满，请稍后重试"; return false; }
        const std::string token = VideoHttpRandom();
        if (token.empty()) { message = "视频服务随机源不可用"; return false; }
        RapidJsonDocument document;
        document.addString("path", path);
        document.addString("version", version);
        document.addString("type", audioFormat.empty() ? "video/mp4" : audioFormat == "jpg" ? "image/jpeg" :
            audioFormat == "png" ? "image/png" : audioFormat == "wav" ? "audio/wav" : "audio/mpeg");
        document.addString("expires", std::to_string(cutoff));
        document.addInt("schema", 2);
        document.addString("capability", token);
        document.addString("issuer", s_videoTicketDirectory.substr(s_videoTicketDirectory.find_last_of("/\\") + 1));
        document.addString("resource", resource);
        document.addString("grant", grant);
        document.addString("issued", std::to_string(now));
        document.addInt("lifetime", lifetime);
        document.addString("bytes", std::to_string(bytes));
        document.addString("stamp", std::to_string(stamp));
        const std::string body = document.toString();
        if (body.size() > 8192) { message = "Media lease record exceeds its budget"; return false; }
        const std::string target = CSystem::joinPath(s_videoTicketDirectory, token + ".json");
        const std::string temporary = target + ".partial";
        FILE* file = CSystem::openPrivateBinaryOutputFile(CStringManager::Utf8ToUnicode(temporary));
        bool ok = file != nullptr;
        if (file)
        {
            // Tickets belong to this process generation. Closing flushes the stream
            // for the HTTP reader; restart invalidates the entire ticket directory.
            ok = CSystem::writeBinaryOutputFile(file, body.data(), body.size());
            const bool closed = CSystem::closeBinaryOutputFile(file);
            ok = ok && closed;
        }
        ok = ok && CSystem::publishFileUtf8(temporary.c_str(), target.c_str(), false);
        if (!ok) { CSystem::deleteFile(CStringManager::Utf8ToUnicode(temporary)); message = "视频地址保存失败"; return false; }
        selected.token = token;
        selected.key = key;
        selected.expires = cutoff;
        if (!s_byToken.tryInsert(token, selected, true, false).m_committed)
        {
            CSystem::deleteFile(CStringManager::Utf8ToUnicode(target));
            message = "无法登记媒体地址";
            return false;
        }
        reservation.committed = true;
        // A concurrent refresh may install another valid URL. Both files keep
        // their own lifetime; this index is only a reuse hint.
        s_byKey.trySet(key, selected);

    }
    url = base + (audioFormat.empty() ? "/video/" : (audioFormat == "jpg" || audioFormat == "png") ? "/image/" : "/audio/") + selected.token +
        (audioFormat.empty() ? ".mp4" : "." + audioFormat);
    if (expiresIn) *expiresIn = static_cast<int32_t>(selected.expires - now);
    return true;
}
