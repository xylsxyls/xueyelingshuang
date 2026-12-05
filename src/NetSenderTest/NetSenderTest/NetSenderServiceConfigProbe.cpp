#ifdef NET_SENDER_IDENTITY_FIXTURE
// 子程序在本模块构建实际服务类；主测试从准备好的 SDK 导入这些类。
#include "../../NetSender/NetSender/src/NetSenderMacro.h"
#include "../../NetSender/NetSender/src/NetSenderAPI.h"
#endif
#include "NetSenderServiceConfigCases.h"

SenderConfigProbe::SenderConfigProbe() : m_calls(0), m_events(0), m_result(NI_NOT_FOUND) {}

void SenderConfigProbe::onServiceReady(uint64_t) { ++m_events; }

bool SenderConfigProbe::onServiceFrame(const NetInterfaceFrame&, const NetInterfaceOrigin&) { ++m_events; return true; }

void SenderConfigProbe::onServiceClosed(int32_t) { ++m_events; }

void SenderConfigProbe::onGatewayServiceReady() { ++m_events; }

void SenderConfigProbe::onGatewayClientReady(uint64_t, uint32_t, const NetInterfaceOrigin&) { ++m_events; }

bool SenderConfigProbe::onGatewayClientFrame(uint64_t, uint32_t, const NetInterfaceFrame&, const NetInterfaceOrigin&) { ++m_events; return true; }

void SenderConfigProbe::onGatewayClientClosed(uint64_t, int32_t) { ++m_events; }

void SenderConfigProbe::onGatewayServiceClosed(int32_t) { ++m_events; }

int32_t SenderUnusedProof(void* /*context*/, const uint8_t* /*input*/, uint32_t /*inputSize*/,
                                 uint8_t* /*output*/, uint32_t /*outputSize*/)
{
    return NI_PROTOCOL_ERROR;
}