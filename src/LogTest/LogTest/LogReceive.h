#pragma once
#include "ProcessWork/ProcessWorkAPI.h"
#include <atomic>

class NetReceive;
class LogOutput;

class LogReceive : public ProcessReceiveCallback
{
public:
    LogReceive(LogOutput& screen, LogOutput& file, NetReceive& network, std::atomic<bool>& stopping);
    void receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type) override;

private:
    LogOutput& m_screen;
    LogOutput& m_file;
    NetReceive& m_network;
    std::atomic<bool>& m_stopping;
};