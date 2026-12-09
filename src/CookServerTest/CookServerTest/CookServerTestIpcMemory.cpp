#include "CookServerTestIpcMemory.h"
#include "../../CookServer/CookServer/CookProcessMemory.h"
#include "CSystem/CSystemAPI.h"
#include "NetSender/NetSenderAPI.h"
#include "ProcessWork/ProcessWorkAPI.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <iostream>

namespace {
const uint32_t Payload = 128 * 1024;

// 测试主动暂停第一条回调以制造积压；生产链路不插入任何测试等待。
class PausedReader : public ProcessReceiveCallback
{
public:
    PausedReader() : pattern(Payload, 'x'), paused(true), count(0), valid(true) {}
    void receive(int32_t, const char* data, int32_t size, MessageType) override
    {
        while (paused.load()) CSystem::Sleep(1);
        uint32_t sequence = 0;
        if (size != static_cast<int32_t>(Payload)) { valid.store(false); return; }
        std::memcpy(&sequence, data, sizeof(sequence));
        if (sequence != count.load() || std::memcmp(data + sizeof(sequence), pattern.data() + sizeof(sequence),
            Payload - sizeof(sequence)) != 0) valid.store(false);
        ++count;
    }
    const std::string pattern;
    std::atomic<bool> paused;
    std::atomic<uint32_t> count;
    std::atomic<bool> valid;
};

/** 发送带顺序号的满载消息，检查背压后续传及 60 秒空闲回收。 */
bool sendBurst(ProcessWork& work, PausedReader& reader)
{
    if (work.receiveBufferCount() != 8 || work.receivePayloadLimit() != Payload) return false;
    NetSenderIpcChannel sender;
    const int32_t pid = CSystem::currentProcessPid();
    if (sender.open(pid, pid, Payload) != NET_SENDER_IPC_ACCEPTED) return false;
    std::string bytes(Payload + 1, 'x');
    if (sender.trySend(reinterpret_cast<const uint8_t*>(bytes.data()), Payload + 1, JSON_MESSAGE) != NET_SENDER_IPC_TOO_LARGE) return false;
    const uint64_t began = CSystem::monotonicMilliseconds();
    uint32_t sent = 0;
    int32_t peak = 8;
    bool backpressure = false;
    while (sent < 128 && CSystem::monotonicMilliseconds() - began < 15000)
    {
        std::memcpy(&bytes[0], &sent, sizeof(sent));
        const int32_t result = sender.trySend(reinterpret_cast<const uint8_t*>(bytes.data()), Payload, JSON_MESSAGE);
        if (result == NET_SENDER_IPC_ACCEPTED) ++sent;
        else if (NetSenderIpcChannel::retryable(result)) { backpressure = true; CSystem::Sleep(1); }
        else return false;
        peak = (std::max)(peak, work.receiveBufferCount());
        if (peak > 64) return false;
        if (peak == 64 || CSystem::monotonicMilliseconds() - began > 4000) reader.paused.store(false);
    }
    reader.paused.store(false);
    while (reader.count.load() < sent && CSystem::monotonicMilliseconds() - began < 20000) CSystem::Sleep(5);
    sender.close();
    if (sent != 128 || reader.count.load() != sent || !reader.valid.load() || peak <= 8 || !backpressure) return false;
    const uint64_t idle = CSystem::monotonicMilliseconds();
    while (work.receiveBufferCount() > 8 && CSystem::monotonicMilliseconds() - idle < 90000) CSystem::Sleep(100);
    std::cout << "IPC messages=" << sent << " payloadBytes=" << Payload << " peakBlocks=" << peak
              << " idleBlocks=" << work.receiveBufferCount() << std::endl;
    return work.receiveBufferCount() == 8;
}
}

bool verifyCookIpcMemory()
{
    PausedReader reader;
    std::string error;
    if (!CookProcessMemory::configure(error)) { std::cerr << error << std::endl; return false; }
    ProcessWork& work = ProcessWork::instance();
    if (!work.addProcessReceiveCallback(&reader)) return false;
    bool ok = false;
    try { ok = CookProcessMemory::startReceiver(error) && sendBurst(work, reader); }
    catch (...) { ok = false; }
    reader.paused.store(false);
    if (!error.empty()) std::cerr << error << std::endl;
    return work.uninitReceiveCallback(&reader) && ok;
}
