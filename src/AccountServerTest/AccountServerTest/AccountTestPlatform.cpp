#include "AccountTestPlatform.h"

intptr_t AccountTestPlatform::createObservedOutputFile(const char* path)
{
#ifdef _WIN32
    return CSystem::createObservedOutputFile(path);
#else
    // mode=2在正式系统库中为独占新建；不覆盖旧报告。
    return CSystem::openFileHandle(path, 2);
#endif
}

uint32_t AccountTestPlatform::startCapturedProcess(const std::string& executable,
    const std::vector<std::string>& arguments, const std::string& output, uint32_t& pid, uint64_t& monitor)
{
#ifdef _WIN32
    return CSystem::startCapturedProcess(executable, arguments, output, pid, monitor);
#else
    (void)executable; (void)arguments; (void)output;
    pid = 0; monitor = 0;
    return 95;
#endif
}

bool AccountTestPlatform::queryProcessResources(uint64_t monitor, uint64_t& privateBytes, uint64_t& workingSet,
    uint64_t& cpuTime100ns, uint32_t& handles, uint32_t& threads)
{
#ifdef _WIN32
    return CSystem::queryProcessResources(monitor, privateBytes, workingSet, cpuTime100ns, handles, threads);
#else
    (void)monitor;
    privateBytes = 0; workingSet = 0; cpuTime100ns = 0; handles = 0; threads = 0;
    return false;
#endif
}