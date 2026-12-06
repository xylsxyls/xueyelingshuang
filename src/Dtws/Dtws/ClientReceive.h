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
    enum Status { Starting, StartFailed, QueueUnavailable, IdentityUnavailable, Connecting, ConnectionFailed, Connected };
    typedef std::function<bool(std::string&, uint8_t (&)[16])> LoadIdentity;
    typedef std::function<void(Status, int32_t)> StatusChanged;
    ClientReceive(const LoadIdentity& loadIdentity, const Dispatch& dispatch, const StatusChanged& changed);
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
    void report(Status status, int32_t code = NI_OK);

    std::string m_name;
    Dispatch m_dispatch;
    LoadIdentity m_loadIdentity;
    StatusChanged m_changed;
    Status m_status;
    int32_t m_statusCode;
    NetSenderGatewayOptions m_options;
    NetSenderClient* m_client;
    LockFreeQueue<DtwsCommand> m_commands;
    std::atomic<uint64_t> m_registered;
    std::atomic<bool> m_stop;
    uint64_t m_session;
    uint64_t m_pending;
    bool m_superseded;
    bool m_unposted;
    bool m_reconnect;
    bool m_haveCommand;
    DtwsCommand m_current;
};
