#pragma once
#include "NetLineManager.h"
#include "NetSender/NetSenderAPI.h"

class LogTestServerReceive : public NetSenderServiceGatewayListener
{
public:
    LogTestServerReceive(NetSenderServiceGateway& service, bool lowMemory);
    void advance();
    bool closed() const;
    void onGatewayServiceReady() override;
    void onGatewayClientReady(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin) override;
    bool onGatewayClientFrame(uint64_t channel, uint32_t role, const NetInterfaceFrame& frame,
        const NetInterfaceOrigin& origin) override;
    void onGatewayClientClosed(uint64_t channel, int32_t reason) override;
    void onGatewayServiceClosed(int32_t reason) override;

private:
    void finishRequest();
    NetSenderServiceGateway& m_service;
    const bool m_lowMemory;
    NetLineManager m_clients;
    std::string m_iniPath;
    std::vector<uint64_t> m_targets;
    std::string m_payload;
    size_t m_next;
    uint64_t m_request;
    uint64_t m_source;
    uint64_t m_deadline;
    uint32_t m_type;
    uint32_t m_status;
    bool m_closed;
};