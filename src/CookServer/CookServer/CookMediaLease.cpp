#include "CookMediaLease.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <ctime>

/** 有界无符号十进制字段，拒绝符号、溢出和空值。
@param [in] text 十进制文本
@param [out] value 成功时的非负值
@return 是否完整合法
*/
static bool MediaLeaseNumber(const std::string& text, int64_t& value)
{
    value = 0;
    if (text.empty() || text.size() > 19) return false;
    for (char digit : text)
    {
        if (digit < '0' || digit > '9' || value > (INT64_MAX - (digit - '0')) / 10) return false;
        value = value * 10 + digit - '0';
    }
    return true;
}

CookMediaLease::CookMediaLease(const std::string& issuer) : m_issuer(issuer)
{
}

bool CookMediaLease::deadline(const std::string& grant, int64_t now, int32_t lifetime, int64_t& expires)
{
    expires = 0;
    RapidJsonDocument identity;
    if (grant.empty() || grant.size() > 2048 || !identity.parse(grant) || !identity.isObject() ||
        identity.getIntOrDefault("product", 0) != 100 || now <= 0 || lifetime <= 0 || lifetime > 604800) return false;
    const std::string uid = identity.getStringOrDefault("uid", "");
    const std::string generation = identity.getStringOrDefault("generation", "");
    int64_t verified = 0, session = 0, vip = 0;
    if (uid.empty() || uid.size() > 128 || uid.find_first_of("\r\n\t") != std::string::npos ||
        generation.size() != 32 || generation.find_first_not_of("0123456789abcdef") != std::string::npos ||
        !MediaLeaseNumber(identity.getStringOrDefault("verified", ""), verified) || verified <= 0 || verified > now + 60 ||
        now - verified > 120 || !MediaLeaseNumber(identity.getStringOrDefault("sessionExpires", ""), session) || session <= now) return false;
    expires = (std::min)(now + lifetime, session);
    const int32_t required = identity.getIntOrDefault("requiredVip", -1);
    if (required < 0 || required > 100) return false;
    if (required > 0)
    {
        if (identity.getIntOrDefault("vipLevel", 0) < required ||
            !MediaLeaseNumber(identity.getStringOrDefault("vipUntil", ""), vip) || vip <= now) return false;
        expires = (std::min)(expires, vip);
    }
    return expires > now;
}

CookVideoHttpAdmission CookMediaLease::authorize(const std::string& capability, const std::string& method,
    const std::string& descriptor, const std::string& path, const std::string& version)
{
    if (m_issuer.size() != 64 || m_issuer.find_first_not_of("0123456789abcdef") != std::string::npos)
        return COOK_VIDEO_HTTP_UNAVAILABLE;
    RapidJsonDocument record;
    if (descriptor.size() > 8192 || !record.parse(descriptor) || !record.isObject() ||
        record.getIntOrDefault("schema", 0) != 2 || record.getStringOrDefault("issuer", "") != m_issuer ||
        record.getStringOrDefault("capability", "") != capability || record.getStringOrDefault("path", "") != path ||
        record.getStringOrDefault("version", "") != version || record.getStringOrDefault("resource", "").empty() ||
        record.getStringOrDefault("resource", "").size() > 256 || (method != "GET" && method != "HEAD")) return COOK_VIDEO_HTTP_DENIED;
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    int64_t issued = 0, expires = 0, bound = 0;
    if (!MediaLeaseNumber(record.getStringOrDefault("issued", ""), issued) || issued > now ||
        !MediaLeaseNumber(record.getStringOrDefault("expires", ""), expires) || expires <= now ||
        !deadline(record.getStringOrDefault("grant", ""), issued, record.getIntOrDefault("lifetime", 0), bound) ||
        expires > bound) return COOK_VIDEO_HTTP_DENIED;
    uint64_t bytes = 0, stamp = 0;
    if (!CSystem::fileStampUtf8(path, &bytes, &stamp)) return COOK_VIDEO_HTTP_UNAVAILABLE;
    if (record.getStringOrDefault("bytes", "") != std::to_string(bytes) ||
        record.getStringOrDefault("stamp", "") != std::to_string(stamp)) return COOK_VIDEO_HTTP_DENIED;
    return COOK_VIDEO_HTTP_ADMITTED;
}