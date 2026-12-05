#include "LibuvTcp/LibuvTcpAPI.h"
#include <LibuvTcp/LibuvTcpAPI.h>
#include "NetWorkConcurrencyTestCases.h"
#include "NetGatewayTestAccess.h"
#include "NetSenderTestAccess.h"
#include "NetTestTlsCertificates.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetGatewaySuiteCases.h"
#include <stdexcept>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <algorithm>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

LibuvAcceptTestState::LibuvAcceptTestState() :
m_peer(0),
m_connected(0),
m_closed(0),
m_received(0),
m_valid(true),
m_peers(),
m_peerCloses()
{

}

bool LibuvAcceptTestState::closedOnce() const
{
    if (!m_valid || m_connected == 0 || m_connected > 2 || m_closed != m_connected) { return false; }
    for (uint32_t index = 0; index < m_connected; ++index)
    {
        if (m_peers[index] == 0 || m_peerCloses[index] != 1) { return false; }
    }
    return true;
}