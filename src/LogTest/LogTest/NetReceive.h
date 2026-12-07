#pragma once
#include "NetSender/NetSenderAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include <atomic>
#include <set>

class LogOutput;

struct LogSubmission
{
    uint64_t m_generation;
    std::string m_bytes;
};

// The IPC callback may submit. Only the main executor drives or destroys the desktop client.
class NetReceive : private NetSessionListener
{
public:
    NetReceive(LogOutput& screen, LogOutput& file);
    bool init();
    void submit(const std::string& bytes);
    void poll();
    bool shutdown();

private:
    void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk) override;
    void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail) override;
    void onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* data, uint32_t size) override;
    bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame) override;
    void advance();

    LogOutput& m_screen;
    LogOutput& m_file;
    NetSenderGatewayOptions m_options;
    NetSenderClient* m_client;
    LockFreeQueue<LogSubmission> m_queue;
    std::string m_name;
    LogSubmission m_next;
    std::atomic<uint64_t> m_registered;
    uint64_t m_generation;
    uint64_t m_pending;
    uint64_t m_retryAt;
    int32_t m_startResult;
    std::set<uint64_t> m_requests;
    uint32_t m_requestLimit;
    std::atomic<uint32_t> m_dropped;
    bool m_connecting;
    bool m_reset;
};