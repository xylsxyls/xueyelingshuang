#include "NetServerFixtureIssue.h"
#include "CEncodeDecode/CEncodeDecodeAPI.h"
#include "FixtureAuthority.h"
#include <ctime>
#include <limits>

/** 生成签发所需的 UTC 日期，拒绝无法表示的本机时间
@param [in] value UTC 秒数
@param [out] text 14 位 UTC 日期和结束符
@return 日期可表示时为 true
*/
static bool FixtureDate(time_t value, char (&text)[15])
{
    struct tm utc = {};
#if defined(_WIN32)
    if (gmtime_s(&utc, &value) != 0)
    {
        return false;
    }
#else
    if (gmtime_r(&value, &utc) == nullptr)
    {
        return false;
    }
#endif
    return std::strftime(text, sizeof(text), "%Y%m%d%H%M%S", &utc) == 14;
}

bool NetServerFixtureIssue::issue(const std::string& name, const std::string& request,
    NetInterfaceEntropyFunction entropy, void* context, std::string& certificate)
{
    const time_t now = std::time(nullptr);
    char first[15] = {}, last[15] = {};
    if (now < 300 || now > (std::numeric_limits<time_t>::max)() - 86400 ||
        !FixtureDate(now - 300, first) || !FixtureDate(now + 86400, last))
    {
        return false;
    }
    CEncodeDecodeCertificateIssue options = {};
    options.m_name = CEncodeDecodeBytes{reinterpret_cast<const uint8_t*>(name.c_str()), static_cast<uint32_t>(name.size() + 1)};
    options.m_request = CEncodeDecodeBytes{reinterpret_cast<const uint8_t*>(request.c_str()), static_cast<uint32_t>(request.size() + 1)};
    options.m_authority = CEncodeDecodeBytes{reinterpret_cast<const uint8_t*>(g_fixtureCA), sizeof(g_fixtureCA)};
    options.m_privateKey = CEncodeDecodeBytes{reinterpret_cast<const uint8_t*>(g_fixtureKey), sizeof(g_fixtureKey)};
    options.m_notBefore = CEncodeDecodeBytes{reinterpret_cast<const uint8_t*>(first), sizeof(first)};
    options.m_notAfter = CEncodeDecodeBytes{reinterpret_cast<const uint8_t*>(last), sizeof(last)};
    options.m_tlsClient = true;
    options.m_tlsServer = true;
    options.m_entropy = entropy;
    options.m_entropyContext = context;
    const uint8_t alias[] = "node.gateway";
    const CEncodeDecodeBytes names[] = {{alias, sizeof(alias)}};
    if (name.compare(0, 5, "node.") == 0)
    {
        options.m_dnsNames = names;
        options.m_dnsNameCount = 1;
    }
    uint8_t bytes[8192] = {};
    uint32_t size = 0;
    if (CEncodeDecode::p256IssueCertificate(options, bytes, sizeof(bytes), &size) != CENCODE_OK || size < 2)
    {
        return false;
    }
    certificate.assign(reinterpret_cast<const char*>(bytes), size - 1);
    return CEncodeDecode::p256VerifyCertificate(certificate, options.m_authority.m_bytes, options.m_authority.m_size,
        name) == CENCODE_OK;
}