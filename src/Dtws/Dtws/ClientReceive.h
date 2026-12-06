#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include "NetSender/NetSenderAPI.h"
#include <functional>
#include <string>

struct DtwsCommand
{
    uint64_t generation;
    uint32_t type;
    bool stopFirst;
};

// All SDK calls belong to doTask. UI and account threads only enqueue value commands.
class ClientReceive : public CTask, private NetSessionListener
{
public:
    typedef std::function<void(uint64_t, uint32_t, bool)> Dispatch;
    typedef std::function<void(bool)> AvailabilityChanged;
    ClientReceive(const std::string& name, const uint8_t (&device)[16], const Dispatch& dispatch,
        const AvailabilityChanged& changed = AvailabilityChanged());
    bool available() const;
    bool submit(uint32_t type, bool stopFirst = false);
    uint64_t generation() const;
    void doTask() override;
    void stopTask() override;

private:
    void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk) override;
    void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail) override;
    void onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* data, uint32_t size) override;
    bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame) override;
    void submitNext();
    void publishRegistration(uint64_t generation);

    std::string m_name;
    Dispatch m_dispatch;
    AvailabilityChanged m_changed;
    NetSenderGatewayOptions m_options;
    NetSenderClient* m_client;
    LockFreeQueue<DtwsCommand> m_commands;
    std::atomic<uint64_t> m_registered;
    std::atomic<bool> m_stop;
    uint64_t m_session;
    uint64_t m_pending;
    bool m_superseded;
    bool m_unposted;
    bool m_available;
    bool m_reconnect;
    bool m_haveCommand;
    DtwsCommand m_current;
};