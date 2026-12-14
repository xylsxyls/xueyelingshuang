#include "SemaphoreTestInstrument.h"

const SemaphoreTestInjection* SemaphoreTestInstrument::rules(size_t& count)
{
    // 测试注入只生成到测试构建目录；完整上下文必须唯一匹配当前正式源码。
    static const SemaphoreTestInjection kRules[] =
    {
        // 只在白盒副本记录清理扫描访问数，不在生产代码里增加计量分支。
        {
            "SemaphoreEventPool.cpp",
            "            SemaphoreEventRecord* node = reinterpret_cast<SemaphoreEventRecord*>(current);\n            const uintptr_t next = node->m_next.load();",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n            SemaphoreTestPoolHook(12, this);\n#endif\n"
        },
        {
            "SemaphoreCount.cpp",
            "            SemaphoreEventRecord* item = reinterpret_cast<SemaphoreEventRecord*>(current);\n            uintptr_t next = item->m_next.load();",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n            SemaphoreTestPoolHook(12, this);\n#endif\n"
        },
        // 在已观察缺槽或命中阈值、尚未复查增长需求时让其他申请者补足空闲记录。
        {
            "SemaphoreEventPool.cpp",
            "SemaphoreResult SemaphoreEventPool::requestGrowth(size_t& count, const SemaphoreDeadline* deadline)\n{\n",
            102,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestPoolHook(11, this);\n#endif\n"
        },
        // 移动端撤名和解映射在调用前注入，描述符在真正关闭后才模拟错误，防止夹具自身泄漏。
        {
            "SemaphoreProcessMemory.cpp",
            "        if (::unlinkat(m_directoryDescriptor, m_name.c_str(), 0) != 0 && errno != ENOENT)",
            12,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n            SemaphoreTestFault(42) != 0 ? (errno = EACCES, true) :\n#endif\n            "
        },
        {
            "SemaphoreProcessMemory.cpp",
            "        if (::munmap(m_words, 2 * sizeof(int32_t)) != 0)",
            12,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n            SemaphoreTestFault(43) != 0 ? (errno = EAGAIN, true) :\n#endif\n            "
        },
        {
            "SemaphoreProcessMemory.cpp",
            "        m_descriptor = -1;\n        if (::close(descriptor) != 0)",
            63,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n            || (SemaphoreTestFault(44) != 0 && (errno = EIO, true))\n#endif\n            "
        },
        // 模拟禁止睡眠的宿主、独占摘头后的暂停，以及 POSIX 计数到达系统上限。
        {
            "SemaphoreWake.cpp",
            "bool SemaphoreWake::canBlock()\n{\n",
            33,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    if (SemaphoreTestFault(39) != 0)\n    {\n        return false;\n    }\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "            recycleHead(record);\n            return notified;",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n            SemaphoreTestPoolHook(13, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "    if (::sem_post(static_cast<sem_t*>(m_processSemaphore)) == 0)",
            8,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestFault(40) != 0 ? (errno = EOVERFLOW, false) :\n#endif\n        "
        },
        // 首次观察计数后暂停，让另一线程先消费，检查正超时是否覆盖首次竞争。
        {
            "Semaphore.cpp",
            "    if (static_cast<int64_t>(next) >= 0 &&\n        m_count.compare_exchange_strong(count, next))",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(39, this);\n#endif\n"
        },
        // 只替换竞争后探测者的本轮观察值，模拟等待期间许可耗尽，不改共享状态或候选的所有权。
        {
            "SemaphoreCount.cpp",
            "        if (current != 0 && current <= directLimit())",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        if (probe && candidate != nullptr && SemaphoreTestFault(38) != 0)\n        {\n            current = 0;\n        }\n#endif\n"
        },
        // 延迟整批申请，并在登记、大计数替换和移动共享计数消费时构造可重复的竞争。
        {
            "SemaphoreEventPool.cpp",
            "        SemaphoreEventRecord* node = new (std::nothrow) SemaphoreEventRecord;\n        if (node == nullptr)",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestPoolHook(10, this);\n#endif\n"
        },
        {
            "SemaphoreCount.cpp",
            "        if (state.compare_exchange_weak(current, encode(candidate)))",
            12,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n            !SemaphoreTestLostConsumption() &&\n#endif\n            "
        },
        {
            "SemaphoreCount.cpp",
            "    if (!state.compare_exchange_strong(expected, desired))",
            8,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestLostConsumption() ||\n#endif\n        "
        },
        {
            "Semaphore.cpp",
            "            if (SemaphoreProcessMemory::compareExchange(words, count, count - 1))",
            16,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n                !SemaphoreTestLostConsumption() &&\n#endif\n                "
        },
        {
            "SemaphoreWake.cpp",
            "    if (::syscall(SYS_futex, &word, FUTEX_WAIT_PRIVATE, expected, duration, nullptr, 0) == 0)",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestObserveFutex(duration[0], duration[1]);\n#endif\n"
        },
        // 仅在私有副本中模拟一次读者额度不足，另在选出最早等待者后安排真实竞争。
        {
            "SemaphoreEventPool.cpp",
            "SemaphoreResult SemaphoreEventPool::notify(bool all, SemaphoreWake* wake)\n{\n",
            76,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    const int32_t step = SemaphoreTestRetryStep();\n    if (step == 1 || step >= 3)\n    {\n        return SemaphoreResult(SEMAPHORE_BUSY);\n    }\n    if (step == 2 || SemaphoreTestFault(28) != 0)\n    {\n        return SemaphoreResult(SEMAPHORE_CAPACITY);\n    }\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "    if (m_wake.hasWaiters())\n",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(4, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "SemaphoreResult Semaphore::publishProcess()\n{\n",
            46,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(10, this);\n    const int32_t step = SemaphoreTestRetryStep();\n    if (step != 0)\n    {\n        return SemaphoreResult(step == 2 ? SEMAPHORE_OVERFLOW : SEMAPHORE_BUSY);\n    }\n    const int32_t injected = SemaphoreTestFault(11);\n    if (injected != 0)\n    {\n        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, injected);\n    }\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "SemaphoreResult Semaphore::waitProcess(const SemaphoreDeadline& deadline, bool infinite)\n{\n",
            91,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    const int32_t injected = SemaphoreTestFault(12);\n    if (injected != 0)\n    {\n        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, injected);\n    }\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "        m_exiting.fetch_add(1, std::memory_order_release);\n",
            59,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestPoolHook(9, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "SemaphoreResult Semaphore::createProcessResult(const std::string& name, int32_t signalCount)",
            0,
            "#ifdef SEMAPHORE_TEST_POSIX_NAME\n#undef _WIN32\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "SemaphoreResult Semaphore::prepareEventPool(SemaphoreEventPool*& pool)",
            0,
            "#ifdef SEMAPHORE_TEST_POSIX_NAME\n#define _WIN32 1\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "        SemaphoreEventRecord* next = borrowed->m_retiredNext;",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestPoolHook(7, this);\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "        uint32_t references = head->m_retiredReferences.load();",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestPoolHook(8, this);\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "            const SemaphoreResult woke = wake->notify(&node->m_state);",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n                SemaphoreTestPoolHook(6, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "    return waitRecord(record, deadline, pool);",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(1, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "    DWORD waited = ::SignalObjectAndWait(\n        m_processSemaphore, waitOn.m_processSemaphore, timeout < 0 ? INFINITE : static_cast<DWORD>(timeout), FALSE);\n    DWORD error = waited == WAIT_FAILED ? ::GetLastError() : 0;\n    if (waited == WAIT_OBJECT_0)\n    {\n        return SemaphoreSignalWaitResult(SEMAPHORE_OK, SEMAPHORE_COMMIT_DONE, SEMAPHORE_COMMIT_DONE);",
            223,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    const int32_t ambiguous = SemaphoreTestFault(13);\n    if (ambiguous != 0)\n    {\n        // \346\250\241\346\213\237\347\263\273\347\273\237\345\234\250\351\230\266\346\256\265\347\273\223\346\236\234\344\270\215\346\230\216\346\227\266\345\244\261\350\264\245\357\274\233\345\267\262\344\272\247\347\224\237\347\232\204\347\234\237\345\256\236\345\211\257\344\275\234\347\224\250\344\270\215\350\203\275\350\242\253\346\265\213\350\257\225\345\233\236\346\273\232\343\200\202\n        waited = WAIT_FAILED;\n        error = static_cast<DWORD>(ambiguous);\n    }\n#endif\n"
        },

        {
            "SemaphoreWake.cpp",
            "SemaphoreResult SemaphoreWake::sleep(\n    uint32_t expected, uint32_t milliseconds, std::atomic<uint32_t>* address, const SemaphoreDeadline* deadline)\n{\n",
            153,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    const int32_t injected = SemaphoreTestFault(3);\n    if (injected != 0)\n    {\n        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, injected);\n    }\n    SemaphoreTestObserveSlice(milliseconds);\n    SemaphoreTestWakeHook();\n    if (SemaphoreTestSpuriousWake())\n    {\n        return SemaphoreResult();\n    }\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "    const DWORD result = ::WaitForSingleObject(m_handle, milliseconds);",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(34, nullptr);\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "    if (::ResetEvent(waitOn.m_handle))",
            8,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        (SemaphoreTestFault(29) != 0 ? (::SetLastError(123), false) : true) &&\n#endif\n        "
        },
        {
            "SemaphoreWake.cpp",
            "    if (::ResetEvent(waitOn.m_handle))\n    {\n",
            45,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestHook(30, nullptr);\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "    if (!::SetEvent(m_handle))\n    {\n        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, static_cast<int32_t>(::GetLastError()));\n    }\n",
            146,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(33, nullptr);\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "        const DWORD waited = ::SignalObjectAndWait(m_handle, waitOn.m_handle, milliseconds, FALSE);",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestHook(32, nullptr);\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "        const DWORD waited = ::SignalObjectAndWait(m_handle, waitOn.m_handle, milliseconds, FALSE);",
            29,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n            SemaphoreTestFault(30) != 0 ? (::SetLastError(123), WAIT_FAILED) :\n#endif\n            "
        },
        {
            "SemaphoreWake.cpp",
            "SemaphoreResult SemaphoreWake::signalAndSleep(SemaphoreWake& waitOn, uint32_t expected, uint32_t milliseconds,\n    const SemaphoreDeadline* deadline)\n{\n#ifdef _WIN32\n",
            166,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestObserveSlice(milliseconds);\n    const int32_t injected = SemaphoreTestFault(2);\n    if (injected != 0)\n    {\n        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, injected);\n    }\n    SemaphoreTestWakeHook();\n    if (SemaphoreTestSpuriousWake())\n    {\n        return SemaphoreResult();\n    }\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "    {\n        return SemaphoreResult(SEMAPHORE_UNSUPPORTED);\n    }\n#ifdef _WIN32\n    if (m_handle == nullptr)\n    {",
            67,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    const int32_t injected = SemaphoreTestFault(14);\n    if (injected != 0)\n    {\n        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, injected);\n    }\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "SemaphoreResult SemaphoreWake::notify(std::atomic<uint32_t>* address)\n{\n",
            72,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(31, nullptr);\n    const int32_t injected = SemaphoreTestFault(2);\n    if (injected != 0)\n    {\n        return SemaphoreResult(SEMAPHORE_SYSTEM_ERROR, false, injected);\n    }\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "#elif defined(__APPLE__)\n    m_handle = dispatch_semaphore_create(0);",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestBackend(canWaitAddress());\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "        m_waitAddress = reinterpret_cast<void*>(::GetProcAddress(kernel, \"WaitOnAddress\"));\n",
            92,
            "#ifdef SEMAPHORE_TEST_LEGACY_WAKE\n        m_waitAddress = nullptr;\n        ::SetLastError(ERROR_PROC_NOT_FOUND);\n#endif\n"
        },
        {
            "SemaphoreWake.cpp",
            "m_initializationError(0)\n{\n",
            27,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    if (SemaphoreTestFault(1) != 0)\n    {\n        failInitialization(SEMAPHORE_SYSTEM_ERROR, 8);\n        return;\n    }\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "    uintptr_t current = m_head.load();\n    bool delivered = false;\n    SemaphoreResult result;",
            39,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestPoolHook(1, this);\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "    do\n    {\n        record->m_next.store(head, std::memory_order_relaxed);\n",
            76,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestPoolHook(3, this);\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "    m_freeCount.fetch_add(reserved);\n    putFree(first, last);\n    // \346\211\271\346\254\241\346\216\245\345\205\245\345\217\257\347\224\250\351\223\276\344\271\213\345\220\216\346\211\215\350\275\254\344\270\272\345\267\262\345\217\221\345\270\203\345\256\271\351\207\217\357\274\214\346\232\202\345\201\234\345\217\221\345\270\203\350\200\205\344\270\215\350\203\275\346\217\220\345\211\215\350\200\227\345\260\275\345\217\257\347\224\250\351\242\235\345\272\246\n    // \350\277\220\350\241\214\346\234\237\350\260\203\347\224\250\350\200\205\346\214\201\346\234\211\350\257\273\350\200\205\344\277\235\346\212\244\357\274\214\346\226\260\345\242\236\345\256\271\351\207\217\345\205\245\350\264\246\345\211\215\344\270\215\344\274\232\347\211\251\347\220\206\347\274\251\345\256\271",
            37,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestPoolHook(5, this);\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "        SemaphoreEventRecord* node = new (std::nothrow) SemaphoreEventRecord;",
            37,
            "SemaphoreTestFault(4) != 0 ? nullptr : "
        },
        {
            "SemaphoreEventPool.cpp",
            "    SemaphoreEventRecord* first = nullptr;\n    SemaphoreEventRecord* last = nullptr;\n    for (size_t index = 0; index < reserved; ++index)",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestPoolHook(4, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "#include \"SemaphoreProcessMemory.h\"\n",
            0,
            "#if defined(_WIN32) && defined(PROCESS_WORK_PORTABLE_NOTIFY)\n#include \"SemaphoreTestProcessMemory.h\"\n#else\n"
        },
        {
            "Semaphore.cpp",
            "#include \"SemaphoreProcessMemory.h\"\n",
            36,
            "#endif\n"
        },
        {
            "Semaphore.cpp",
            "SemaphoreResult Semaphore::waitCount(bool infinite, uint32_t timeout)\n{\n",
            72,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(40, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "        return probeCount();",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(5, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "if (m_count.compare_exchange_strong(count, next))\n        {\n            SemaphoreResult result = notify ? m_wake.notify() : SemaphoreResult();",
            60,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(4, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "SemaphoreResult Semaphore::waitForDelivery(SemaphoreEventRecord& record, const SemaphoreDeadline& deadline, bool direct)\n{\n",
            123,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(7, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "        if (record.m_state.load() == 1)\n        {\n            return SemaphoreResult();\n        }\n",
            98,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(2, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "            return SemaphoreResult(SEMAPHORE_TIMEOUT);\n        }\n        const SemaphoreResult slept = m_wake.sleep(expected, slice, direct ? &record.m_state : nullptr, &deadline);",
            65,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(9, this);\n    SemaphoreTestHook(3, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "        if (slice == 0)\n        {\n            return SemaphoreResult(SEMAPHORE_TIMEOUT);\n        }\n        const SemaphoreResult slept =",
            34,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(5, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "SemaphoreResult Semaphore::waitCountCompetitive(const SemaphoreDeadline& deadline, bool& priority)\n{\n    priority = false;\n    SemaphoreResult result = m_wake.enterWait();\n    if (result.status != SEMAPHORE_OK)\n    {\n        return result;\n    }\n    // \346\231\256\351\200\232\347\255\211\345\276\205\345\205\210\345\244\215\347\224\250\345\205\261\344\272\253\347\263\273\347\273\237\346\217\220\347\244\272\357\274\233\345\215\225\346\254\241\347\255\211\345\276\205\350\276\276\345\210\260\351\205\215\347\275\256\347\232\204\345\215\207\347\272\247\346\227\266\351\227\264\344\273\215\346\234\252\345\217\226\345\276\227\350\256\270\345\217\257\345\220\216\345\206\215\350\277\233\345\205\245\344\274\230\345\205\210\344\272\244\344\273\230\351\223\276\343\200\202\n    // \350\277\231\346\230\257\351\230\262\346\255\242\351\225\277\346\234\237\346\212\242\344\270\215\345\210\260\350\256\270\345\217\257\347\232\204\345\215\207\347\272\247\346\227\266\351\227\264\357\274\214\344\270\215\346\230\257\346\257\217\344\270\252\347\272\277\347\250\213\345\277\205\351\241\273\347\255\211\345\276\205\347\232\204\346\227\266\351\227\264\346\210\226\350\260\203\345\272\246\344\270\212\351\231\220\343\200\202\n    const SemaphoreDeadline promotion(false, m_policy.m_promotionMilliseconds);\n",
            579,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(7, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "    uint32_t contention = 0;\n    for (;;)\n    {\n        const uint32_t expected = m_wake.snapshot();\n        uint64_t state = 0;\n        if (consumeCount(&state))\n        {\n            result = SemaphoreResult(SEMAPHORE_OK, true);\n            break;\n        }\n",
            260,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(2, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "            priority = true;\n            result = SemaphoreResult();\n            break;\n        }\n        if (slice == 0)\n        {\n            result = SemaphoreResult(SEMAPHORE_TIMEOUT);\n            break;\n        }\n",
            218,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(3, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "            priority = true;\n            result = SemaphoreResult();\n            break;\n        }\n        if (slice == 0)\n        {\n",
            132,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(5, this);\n#endif\n"
        },
        {
            "SemaphoreEventPool.cpp",
            "        SemaphoreEventRecord* node = all ? reinterpret_cast<SemaphoreEventRecord*>(current) : oldest(current, &previous);\n",
            122,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestPoolHook(2, this);\n#endif\n"
        },
        {
            "SemaphoreCount.cpp",
            "            SemaphoreResult result = notify ? wake.notify(wake.canWaitAddress() ? &selected->m_state : nullptr) : SemaphoreResult();\n            result.committed = true;\n",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(4, nullptr);\n#endif\n"
        },
        {
            "SemaphoreCount.cpp",
            "        candidate->m_next.store(current == 0 ? 0 : reinterpret_cast<uintptr_t>(node(current)), std::memory_order_relaxed);\n        if (state.compare_exchange_weak(current, encode(candidate)))\n        {\n            record = candidate;\n",
            234,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestHook(8, nullptr);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "void Semaphore::reset()\n{\n    // \345\244\226\351\203\250\351\235\231\346\255\242\357\274\233\347\263\273\347\273\237\344\270\255\345\215\263\344\275\277\346\234\211\346\227\247\346\217\220\347\244\272\357\274\214\344\271\237\344\270\215\345\206\215\344\273\243\350\241\250\350\256\270\345\217\257\346\210\226\344\272\213\344\273\266\343\200\202\n    SemaphoreCount* pool = m_countPool.load();\n    if (pool != nullptr)\n    {\n        pool->clear(m_count);\n    }\n    else\n    {\n        m_count.store(0);\n    }\n",
            273,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    uint64_t seed = 0;\n    if (SemaphoreTestCountSeed(this, seed))\n    {\n        if (seed <= (UINT64_MAX >> 1))\n        {\n            m_count.store(seed);\n        }\n        else\n        {\n            SemaphoreCount* prepared = nullptr;\n            if (prepareCountPool(prepared).status != SEMAPHORE_OK)\n            {\n                throw std::runtime_error(\"test seed pool preparation failed\");\n            }\n            m_count.store(UINT64_MAX >> 1);\n            if (!prepared->signal(m_count, m_wake).committed)\n            {\n                throw std::runtime_error(\"test seed count publication failed\");\n            }\n        }\n    }\n#endif\n"
        },
        {
            "SemaphoreCount.cpp",
            "            if (!state.compare_exchange_strong(current, current - 1))",
            16,
            "\n#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n                SemaphoreTestFault(22) != 0 || SemaphoreTestLostConsumption() ||\n#endif\n                "
        },
        {
            "Semaphore.cpp",
            "        if (m_count.compare_exchange_strong(count, next))\n        {\n            SemaphoreResult result = notify ? m_wake.notify() : SemaphoreResult();",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestHook(23, this);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "        struct timespec pause = {};\n        pause.tv_nsec = static_cast<long>(slice) * 1000000;",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestObserveSlice(slice);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "    if (result.status == SEMAPHORE_OK && slot.compare_exchange_strong(pool, candidate.get()))\n    {\n",
            100,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestHook(27, nullptr);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "SemaphoreResult Semaphore::publishCount(bool notify)\n{\n",
            55,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    if (SemaphoreTestFault(37) != 0)\n    {\n        return SemaphoreResult(SEMAPHORE_BUSY);\n    }\n    if (SemaphoreTestFault(36) != 0)\n    {\n        return SemaphoreResult(SEMAPHORE_RETRY);\n    }\n#endif\n"
        },
        {
            "SemaphoreRetry.cpp",
            "        std::this_thread::sleep_for(std::chrono::milliseconds(sleepMilliseconds));",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestObserveCapacitySleep(sleepMilliseconds);\n#endif\n"
        },
        // 让通知从接近上限的比较字开始，避免执行数十亿轮。
        {
            "SemaphoreWake.cpp",
            "    static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t), \"Native wait word must be 32 bits\");\n",
            106,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    if (SemaphoreTestFault(26) != 0)\n    {\n        m_word.store(UINT32_MAX - 1);\n    }\n#endif\n"
        },
        // 只对模拟地址执行编码和解码，不解引用。实际计数值在真实记录发布之前写入。
        {
            "SemaphoreCount.cpp",
            "        replacement->m_idleSince = value;",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        if (SemaphoreTestFault(25) != 0)\n        {\n            const uintptr_t bits = reinterpret_cast<uintptr_t>(replacement) |\n                (uintptr_t(1) << (sizeof(uintptr_t) * 8 - 1));\n            SemaphoreEventRecord* tagged = reinterpret_cast<SemaphoreEventRecord*>(bits);\n            if (node(encode(tagged, true)) != tagged || node(encode(tagged)) != tagged ||\n                (encode(tagged, true) & 1) == 0 || (encode(tagged) & 1) != 0)\n            {\n                return SemaphoreResult(SEMAPHORE_INVALID);\n            }\n        }\n        value = SemaphoreTestLargeCount(value);\n#endif\n"
        },
        {
            "SemaphoreRetry.cpp",
            "        std::this_thread::yield();\n",
            35,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        SemaphoreTestObserveYield();\n#endif\n"
        },
        {
            "SemaphoreRetry.cpp",
            "    for (uint32_t i = 0; i < pauses; ++i)",
            0,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n    SemaphoreTestObservePauses(pauses);\n#endif\n"
        },
        {
            "Semaphore.cpp",
            "    if (static_cast<int64_t>(next) >= 0 &&\n        m_count.compare_exchange_strong(count, next))",
            43,
            "#ifdef SEMAPHORE_TEST_INSTRUMENTATION\n        !SemaphoreTestLostConsumption() &&\n#endif\n"
        }
    };
    count = sizeof(kRules) / sizeof(kRules[0]);
    return kRules;
}