#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <string>

enum LogRecordKind
{
    LogLocal,
    LogRemote,
    LogEnableFile,
    LogDisableFile
};

struct LogRecord
{
    std::string m_bytes;
    LogRecordKind m_kind;
};

// Producers stop before stopTask. The single consumer drains all admitted records before exit.
class LogOutput : public CTask
{
public:
    LogOutput();
    bool init();
    bool waitStarted();
    bool submit(const LogRecord& record);
    void stopTask() override;

protected:
    LockFreeQueue<LogRecord> m_records;
    Semaphore m_available;
    Semaphore m_started;
    std::atomic<bool> m_stopping;
    std::atomic<uint32_t> m_dropped;
};