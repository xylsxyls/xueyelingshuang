#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include "NetSender/NetSenderAPI.h"
#include <atomic>
#include <string>

// All SDK calls belong to doTask. UI and account threads only enqueue value commands.
class ClientReceive : public CTask, private NetSessionListener
{
public:
    explicit ClientReceive(const std::string& name);
    bool submitPrint();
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
    bool loadDevice();

    std::string m_name;
    NetSenderGatewayOptions m_options;
    NetSenderClient* m_client;
    LockFreeQueue<uint64_t> m_commands;
    std::atomic<uint64_t> m_registered;
    std::atomic<bool> m_stop;
    uint64_t m_session;
    uint64_t m_pending;
    bool m_reconnect;
    uint64_t m_commandGeneration;
    bool m_needsPost;
};