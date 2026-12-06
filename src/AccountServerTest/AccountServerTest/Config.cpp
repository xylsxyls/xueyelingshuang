#include "Config.h"

Config::Config() :
m_services(4),
m_durationMs(600000),
m_stageMs(30000),
m_clients(16),
m_requestTimeoutMs(10000),
m_ratePerSecond(0),
m_cycles(32),
m_development(false),
m_minQueryRps(0),
m_maxP95Ms(0),
m_maxP99Ms(0)
{
}

Config& Config::instance()
{
    static Config configuration;
    return configuration;
}