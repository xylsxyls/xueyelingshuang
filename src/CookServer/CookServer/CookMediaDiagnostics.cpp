#include "CookMediaDiagnostics.h"
#include "Config.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"

CookMediaDiagnostics::CookMediaDiagnostics() :
m_bytes(0), m_kbps(0), m_connections(0), m_idleCloses(0), m_writeFailures(0), m_lastSample(0), m_lastBytes(0)
{
}

CookMediaDiagnostics& CookMediaDiagnostics::instance()
{
    static CookMediaDiagnostics s_manager;
    return s_manager;
}

void CookMediaDiagnostics::sample(uint64_t now)
{
    if (m_lastSample == 0)
    {
        m_lastSample = now;
    }
    const uint64_t elapsed = now - m_lastSample;
    if (elapsed >= 1000)
    {
        const uint64_t bytes = m_bytes.load();
        m_kbps.store((bytes - m_lastBytes) * 8 / elapsed);
        m_lastSample = now;
        m_lastBytes = bytes;
    }
}

std::string CookMediaDiagnostics::snapshot()
{
    RapidJsonDocument result;
    result.addBool("ok", true);
    result.addString("scope", "media-http");
    result.addString("sentBytes", std::to_string(m_bytes.load()));
    result.addInt("mediaKbps", static_cast<int32_t>(m_kbps.load()));
    result.addInt("capacityKbps", g_config.m_publicBandwidthKbps);
    result.addInt("connections", static_cast<int32_t>(m_connections.load()));
    result.addString("idleCloses", std::to_string(m_idleCloses.load()));
    result.addString("writeFailures", std::to_string(m_writeFailures.load()));
    return result.toString();
}