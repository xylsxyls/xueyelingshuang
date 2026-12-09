#pragma once
#include "ClientLineManager.h"
#include "NetSender/NetSenderAPI.h"
#include <chrono>

// One accepted request at a time preserves broadcast order during backpressure.
class ServerReceive : public NetSenderServiceListener
{
public:
    explicit ServerReceive(NetSenderService& service);
    void advance();
    bool closed() const;
    void onServiceReady(uint64_t endpoint) override;
    bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin) override;
    void onServiceClosed(int32_t reason) override;

private:
    NetSenderService& m_service;
    ClientLineManager m_clients;
    // Registrations wait for the active request, so this cursor survives backpressure.
    ClientLineManager::Clients::const_iterator m_next;
    uint64_t m_request;
    uint64_t m_sender;
    uint32_t m_type;
    uint32_t m_status;
    bool m_closed;
    std::chrono::steady_clock::time_point m_deadline;
};
