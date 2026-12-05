#include "NetNativeFileTestCases.h"
#include "NetInterfaceNativeTestCases.h"
#include "NetGatewayCrtHookScope.h"
#include "NetIsolatedTest.h"
#include "NetGatewayTest.h"
#include <stdexcept>
#include "NetWork/NetNativeFileIo.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

/** 在调用者的工作目录内排他创建本次用例目录，不接管同名既有目录
@return 本次独占目录的绝对 UTF8 路径；创建失败返回空串
*/
std::string NetNativeFileTestCases::createDirectory()
{
    const std::string token = CSystem::uuid(0);
    const std::string parent = CSystem::canonicalPathUtf8(".", true, true);
    if (token.size() != 32 || parent.empty())
    {
        return std::string();
    }
    const std::string path = CSystem::joinPath(parent, "native-file-test-" + token);
#ifdef _WIN32
    const bool created = CreateDirectoryW(CStringManager::Utf8ToUnicode(path).c_str(), nullptr) != 0;
#else
    const bool created = mkdir(path.c_str(), 0700) == 0;
#endif
    return created ? path : std::string();
}

/** 仅删除本用例排他创建且已清空的目录，失败证据保留在独立目录
@param [in] path 本次拥有的绝对 UTF8 目录；不递归删除文件
@return 空目录已删除时返回 true
*/
bool NetNativeFileTestCases::removeDirectory(const std::string& path)
{
#ifdef _WIN32
    return RemoveDirectoryW(CStringManager::Utf8ToUnicode(path).c_str()) != 0;
#else
    return rmdir(path.c_str()) == 0;
#endif
}

NetNativeFileTestDirectory::NetNativeFileTestDirectory(const char* first, const char* second, const char* third,
    const char* child) :
m_directory(NetNativeFileTestCases::createDirectory()),
m_owned(!m_directory.empty())
{
    if (!m_owned)
    {
        throw std::runtime_error("file fixture exclusive directory");
    }
    try
    {
        const char* names[] = {first, second, third};
        for (size_t index = 0; index < 3; ++index)
        {
            if (names[index] != nullptr)
            {
                m_files[index] = CStringManager::Utf8ToUnicode(CSystem::joinPath(m_directory, names[index]));
            }
        }
        if (child != nullptr)
        {
            m_child = CSystem::joinPath(m_directory, child);
            m_childWide = CStringManager::Utf8ToUnicode(m_child);
        }
    }
    catch (...)
    {
        NetNativeFileTestCases::removeDirectory(m_directory);
        throw;
    }
}

NetNativeFileTestDirectory::~NetNativeFileTestDirectory()
{
    try
    {
        if (finish())
        {
            return;
        }
    }
    catch (...)
    {
        // 析构不能把原用例异常变成进程崩溃，失败仍输出清理证据
    }
    std::fputs("FILE_FIXTURE_CLEANUP_FAILED\n", stderr);
}

bool NetNativeFileTestDirectory::finish()
{
    if (!m_owned)
    {
        return true;
    }
    bool removed = true;
    for (size_t index = 0; index < 3; ++index)
    {
        if (m_files[index].empty())
        {
            continue;
        }
        uint32_t error = 0;
        if (!CSystem::deleteFile(m_files[index], &error))
        {
#ifdef _WIN32
            removed = removed && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND);
#else
            removed = removed && error == ENOENT;
#endif
        }
    }
    if (!m_child.empty())
    {
#ifdef _WIN32
        if (!RemoveDirectoryW(m_childWide.c_str()))
        {
            const DWORD error = GetLastError();
            removed = removed && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND);
        }
#else
        if (rmdir(m_child.c_str()) != 0)
        {
            removed = removed && errno == ENOENT;
        }
#endif
    }
    if (removed && NetNativeFileTestCases::removeDirectory(m_directory))
    {
        m_owned = false;
    }
    return !m_owned;
}

/** 向真实后端提交一个工作并有界等待，返回元数据，借用字节不带出consume
@param [in,out] io 本用例独占后端
@param [in,out] request 分配编号并提交的请求
@param [out] result 完成元数据，bytes清零
@return 是否取得本次唯一完成，不表示result.result成功
*/
static bool NativeFileTestWork(NetNativeFileIo& io, NetFileIoRequest& request, NetFileIoResult& result)
{
    if (io.nextRequestId(request.id) != NI_OK || io.submit(request) != NI_OK)
    {
        return false;
    }
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline)
    {
        NetFileIoResult current = {};
        if (io.peek(current) == NI_READY)
        {
            if (current.id != request.id)
            {
                return false;
            }
            result = current;
            result.bytes = nullptr;
            return io.consume(current.id) == NI_OK && std::chrono::steady_clock::now() < deadline;
        }
        CSystem::Sleep(1);
    }
    return false;
}

/** 等待自己的后端关闭句柄，不阻塞产品网络执行者
@param [in,out] io 用例独占后端
@return 5秒内是否完成
*/
static bool NativeFileTestStop(NetNativeFileIo& io)
{
    io.stop();
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!io.done() && std::chrono::steady_clock::now() < deadline)
    {
        CSystem::Sleep(1);
    }
    return io.done() && std::chrono::steady_clock::now() < deadline;
}

/** 验证测试自身在指定失败出口也回收文件与排他目录
@param [in] cleanup true调用清理审计，false调用基础发布审计
@return 三种实际返回/异常路径均回收成功时true
*/
static bool NativeFileFailureRegression(bool cleanup);

/** 在测试目录运行真实异步文件后端，不读写业务文件
@param [in] failureMode 0正常；1目录创建后返回，2发布后返回，3发布后抛出
@param [out] directoryObserved 可空，保存排他目录用于失败清理核验
@param [out] failureInjected 可空；入口清为 false，仅到达指定失败出口时置为 true
@return 0通过，非0为首次失败
*/
static int NativeFileBasicAudit(uint32_t failureMode = 0, std::string* directoryObserved = nullptr,
    bool* failureInjected = nullptr)
{
    if (failureInjected != nullptr)
    {
        *failureInjected = false;
    }
    uint32_t assertions = 0;
#define NATIVE_FILE_CHECK(condition) { netTestCheckpoint(); ++assertions; if (!(condition)) { std::printf("FAIL line %u: %s\n", static_cast<uint32_t>(__LINE__), #condition); return 1; } }
    NetNativeFileTestDirectory fixture("new-parent/first.tmp", "second.tmp", "published.bin", "new-parent");
    const std::string& root = fixture.m_directory;
    NATIVE_FILE_CHECK(!root.empty());
    if (directoryObserved != nullptr) { *directoryObserved = root; }
    if (failureMode == 1)
    {
        if (failureInjected != nullptr)
        {
            *failureInjected = true;
        }
        return 1;
    }
    const std::string first = CSystem::joinPath(root, "new-parent/first.tmp");
    const std::string second = CSystem::joinPath(root, "second.tmp");
    const std::string published = CSystem::joinPath(root, "published.bin");
    const std::wstring firstWide = CStringManager::Utf8ToUnicode(first);
    const std::wstring secondWide = CStringManager::Utf8ToUnicode(second);
    const std::wstring publishedWide = CStringManager::Utf8ToUnicode(published);
    NetNativeFileIo io;
    NATIVE_FILE_CHECK(io.init() == NI_OK);
    NetFileIoRequest request = {};
    NetFileIoResult result = {};
    request.operation = NET_FILE_IO_OPEN_TEMPORARY;
    request.path = first.c_str();
    NATIVE_FILE_CHECK(NativeFileTestWork(io, request, result) && result.result == NI_OK && result.file != 0);
    NATIVE_FILE_CHECK(CSystem::fileExists(firstWide));
    uint64_t file = result.file;
    const uint8_t expected[] = { 0, 7, 0xff, 0, 0x51, 0x82, 0x36, 1 };
    request = NetFileIoRequest();
    request.operation = NET_FILE_IO_WRITE;
    request.file = file;
    request.flags = 1;
    request.bytes = expected;
    request.size = sizeof(expected);
    NATIVE_FILE_CHECK(NativeFileTestWork(io, request, result) && result.result == NI_OK && result.length == sizeof(expected));
    request = NetFileIoRequest();
    request.operation = NET_FILE_IO_PUBLISH;
    request.file = file;
    request.path = first.c_str();
    request.destination = published.c_str();
    NATIVE_FILE_CHECK(NativeFileTestWork(io, request, result) && result.result == NI_OK);
    NATIVE_FILE_CHECK(!CSystem::fileExists(firstWide) && CSystem::fileExists(publishedWide));
    if (failureMode == 2)
    {
        if (failureInjected != nullptr)
        {
            *failureInjected = true;
        }
        return 1;
    }
    if (failureMode == 3)
    {
        if (failureInjected != nullptr)
        {
            *failureInjected = true;
        }
        throw std::runtime_error("injected native file published exit");
    }
    std::vector<uint8_t> actual;
    NATIVE_FILE_CHECK(CSystem::readBinaryFile(publishedWide, 64, actual) && actual == std::vector<uint8_t>(expected, expected + sizeof(expected)));
    // 既有文件独占创建失败后不能获得删除权
    request = NetFileIoRequest();
    request.operation = NET_FILE_IO_OPEN_TEMPORARY;
    request.path = published.c_str();
    NATIVE_FILE_CHECK(NativeFileTestWork(io, request, result) && result.result != NI_OK);
    NATIVE_FILE_CHECK(CSystem::readBinaryFile(publishedWide, 64, actual) && actual == std::vector<uint8_t>(expected, expected + sizeof(expected)));
    // 错配源路径不能提交或删除另一份文件，拥有的临时文件必须回收
    request.path = second.c_str();
    NATIVE_FILE_CHECK(NativeFileTestWork(io, request, result) && result.result == NI_OK);
    file = result.file;
    request = NetFileIoRequest();
    request.operation = NET_FILE_IO_PUBLISH;
    request.file = file;
    request.path = published.c_str();
    request.destination = first.c_str();
    NATIVE_FILE_CHECK(NativeFileTestWork(io, request, result) && result.result != NI_OK);
    NATIVE_FILE_CHECK(!CSystem::fileExists(secondWide) && CSystem::fileExists(publishedWide));
    // 取消未发布的句柄，stop必须删除自己创建的临时文件
    request = NetFileIoRequest();
    request.operation = NET_FILE_IO_OPEN_TEMPORARY;
    request.path = second.c_str();
    NATIVE_FILE_CHECK(NativeFileTestWork(io, request, result) && result.result == NI_OK);
    NATIVE_FILE_CHECK(CSystem::fileExists(secondWide));
    NATIVE_FILE_CHECK(NativeFileTestStop(io));
    io.uninit();
    NATIVE_FILE_CHECK(!CSystem::fileExists(secondWide) && CSystem::fileExists(publishedWide));
    NATIVE_FILE_CHECK(CSystem::deleteFile(publishedWide));
    NATIVE_FILE_CHECK(fixture.finish());
    std::printf("Native file temporary ownership PASS %u assertions\n", assertions);
    return 0;
#undef NATIVE_FILE_CHECK
}

#include "NetWork/NetNativeFileIoState.h"
#include <CStringManager/CStringManagerAPI.h>
#include <chrono>
#include <cstdio>
#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>
// 测试专用分配预算：-1不限，0开始拒绝普通堆分配
static std::atomic<int32_t> s_cleanupRejectAfter(-1);
// 当前注入窗口观察到的普通堆分配次数
static std::atomic<uint32_t> s_cleanupAllocations(0);
/** 隔离main统计或拒绝普通堆分配
@param [in] operation CRT操作
@param [in] pointer CRT传入的堆块，只在钩子返回前借用；本用例未使用时忽略
@param [in] size CRT请求的字节数，是否参与注入判定由本用例决定
@param [in] block CRT堆块类别，只对普通业务堆块注入
@param [in] request CRT分配序号，本用例不使用
@param [in] filename CRT传入的来源文件名，本用例不读取
@param [in] line 来源代码行号，本用例不使用
@return 非零允许分配，0拒绝
*/
static int __cdecl CleanupMemoryHook(int operation, void* pointer, size_t size, int block, long request, const unsigned char* filename, int line)
{
    (void)pointer;
    (void)size;
    (void)request;
    (void)filename;
    (void)line;
    if ((operation == _HOOK_ALLOC || operation == _HOOK_REALLOC) && block == _NORMAL_BLOCK)
    {
        ++s_cleanupAllocations;
        if (s_cleanupRejectAfter == 0)
        {
            return 0;
        }
        if (s_cleanupRejectAfter > 0)
        {
            --s_cleanupRejectAfter;
        }
    }
    return 1;
}

#endif

/** 在独占测试目录检查Unicode临时文件的低内存关闭和工作线程回收
@param [in] failureMode 0正常；1目录创建后返回，2句柄打开后返回，3异步打开完成后抛出
@param [out] directoryObserved 可空，保存排他目录用于外层失败清理核验
@param [out] failureInjected 可空；入口清为 false，仅到达指定失败出口时置为 true
@return 是否全部通过
*/
bool NetNativeFileTestCases::cleanupAudit(uint32_t failureMode, std::string* directoryObserved, bool* failureInjected)
{
    if (failureInjected != nullptr)
    {
        *failureInjected = false;
    }
#if defined(_WIN32) && defined(_DEBUG)
    NetGatewayCrtHookScope hooks;
#endif
    uint32_t checks = 0;
// 累计检查并保持期限；失败返回子进程错误，作用域恢复堆钩子。
#define CLEANUP_CHECK(value) \
    do \
    { \
        netTestCheckpoint(); \
        ++checks; \
        if (!(value)) \
        { \
            std::printf("Native cleanup line=%d FAIL\n", __LINE__); \
            return false; \
        } \
    } while (0)
    NetWorkFilePools invalidPools;
    invalidPools.m_entries.initialCapacity = 2;
    invalidPools.m_entries.maximumCapacity = 1;
    CLEANUP_CHECK(NetNativeFileIo::configurePools(invalidPools) == NI_INVALID_ARGUMENT);
    NetWorkFilePools invalidQueue;
    invalidQueue.m_queue.maximumCapacity = 0;
    CLEANUP_CHECK(NetNativeFileIo::configurePools(invalidQueue) == NI_INVALID_ARGUMENT);
#if defined(_WIN32) && defined(_DEBUG)
    for (int32_t allocation = 0; allocation < 12; ++allocation)
    {
        NetWorkFilePools pools;
        s_cleanupRejectAfter = allocation;
        const _CRT_ALLOC_HOOK oldHook = _CrtSetAllocHook(CleanupMemoryHook);
        const int32_t result = NetNativeFileIo::configurePools(pools);
        _CrtSetAllocHook(oldHook);
        s_cleanupRejectAfter = -1;
        CLEANUP_CHECK(result == NI_NO_MEMORY || result == NI_OK);
    }
#endif
#if defined(_WIN32) && defined(_DEBUG)
    {
        NetFileIoState cold;
        CLEANUP_CHECK(cold.m_admission.load() == 0);
        bool escaped = false;
        s_cleanupRejectAfter = 0;
        s_cleanupAllocations = 0;
        const _CRT_ALLOC_HOOK oldHook = _CrtSetAllocHook(CleanupMemoryHook);
        try
        {
            cold.stop();
            cold.stop();
        }
        catch (...)
        {
            escaped = true;
        }
        _CrtSetAllocHook(oldHook);
        s_cleanupRejectAfter = -1;
        CLEANUP_CHECK(!escaped && cold.m_stop.load() && s_cleanupAllocations == 0);
    }
#endif
    NetNativeFileTestDirectory fixture("native-cleanup-清理.tmp", nullptr, nullptr);
    const std::string& root = fixture.m_directory;
    CLEANUP_CHECK(!root.empty());
    if (directoryObserved != nullptr) { *directoryObserved = root; }
    if (failureMode == 1)
    {
        if (failureInjected != nullptr)
        {
            *failureInjected = true;
        }
        return false;
    }
    const std::string path = CSystem::joinPath(root, CStringManager::UnicodeToUtf8(L"native-cleanup-\u6e05\u7406.tmp"));
    const std::wstring wide = CStringManager::Utf8ToUnicode(path);
    CLEANUP_CHECK(!path.empty() && !CSystem::fileExists(wide));
    for (uint32_t mode = 0; mode < 3; ++mode)
    {
        std::unique_ptr<NetFileIoHandle> file(new NetFileIoHandle());
        CLEANUP_CHECK(file->openTemporary(path.c_str()) && CSystem::fileExists(wide));
        if (failureMode == 2)
        {
            if (failureInjected != nullptr)
            {
                *failureInjected = true;
            }
            return false;
        }
        bool escaped = false;
        bool cleaned = false;
#if defined(_WIN32) && defined(_DEBUG)
        s_cleanupRejectAfter = 0;
        s_cleanupAllocations = 0;
        const _CRT_ALLOC_HOOK oldHook = _CrtSetAllocHook(CleanupMemoryHook);
#endif
        try
        {
            if (mode == 0)
            {
                cleaned = file->close() && file->close();
            }
            else
            {
                file.reset();
                cleaned = true;
            }
        }
        catch (...)
        {
            escaped = true;
        }
#if defined(_WIN32) && defined(_DEBUG)
        _CrtSetAllocHook(oldHook);
        s_cleanupRejectAfter = -1;
        CLEANUP_CHECK(s_cleanupAllocations == 0);
#endif
        CLEANUP_CHECK(!escaped && cleaned && !CSystem::fileExists(wide));
    }
#if defined(_WIN32) && defined(_DEBUG)
    _CrtMemState before, after;
    _CrtMemCheckpoint(&before);
    uint32_t rejected = 0;
    uint32_t accepted = 0;
    for (int32_t position = 0; position < 80; ++position)
    {
        NetFileIoHandle file;
        bool opened = false;
        s_cleanupRejectAfter = position;
        const _CRT_ALLOC_HOOK oldHook = _CrtSetAllocHook(CleanupMemoryHook);
        try
        {
            opened = file.openTemporary(path.c_str());
        }
        catch (...)
        {
            // 创建路径的分配允许失败，但尚未取得临时文件删除责任。
        }
        _CrtSetAllocHook(oldHook);
        s_cleanupRejectAfter = -1;
        if (opened)
        {
            ++accepted;
            CLEANUP_CHECK(CSystem::fileExists(wide));
        }
        else
        {
            ++rejected;
            CLEANUP_CHECK(!CSystem::fileExists(wide));
        }
        CLEANUP_CHECK(file.close() && !CSystem::fileExists(wide));
    }
    _CrtMemCheckpoint(&after);
    CLEANUP_CHECK(rejected != 0 && accepted != 0);
    CLEANUP_CHECK(before.lCounts[_NORMAL_BLOCK] == after.lCounts[_NORMAL_BLOCK] && before.lSizes[_NORMAL_BLOCK] == after.lSizes[_NORMAL_BLOCK]);
    std::printf("NATIVE_CLEANUP allocation_positions=80 rejected=%u accepted=%u cleanup_allocations=0 heap_delta=0\n", rejected, accepted);
#endif
    // 实际异步文件执行者持有临时句柄；在持续分配失败期间停止并释放。
    NetNativeFileIo io;
    CLEANUP_CHECK(io.init() == NI_OK);
    NetFileIoRequest request = {};
    request.operation = NET_FILE_IO_OPEN_TEMPORARY;
    request.path = path.c_str();
    CLEANUP_CHECK(io.nextRequestId(request.id) == NI_OK && io.submit(request) == NI_OK);
    NetFileIoResult result = {};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (io.peek(result) != NI_READY && std::chrono::steady_clock::now() < deadline)
    {
        CSystem::sleepPrecise(1);
    }
    CLEANUP_CHECK(result.id == request.id && result.result == NI_OK && result.file != 0 &&
        std::chrono::steady_clock::now() < deadline);
    CLEANUP_CHECK(io.consume(result.id) == NI_OK && CSystem::fileExists(wide));
    if (failureMode == 3)
    {
        if (failureInjected != nullptr)
        {
            *failureInjected = true;
        }
        throw std::runtime_error("injected native file async exit");
    }
#if defined(_WIN32) && defined(_DEBUG)
    s_cleanupRejectAfter = 0;
    const _CRT_ALLOC_HOOK oldHook = _CrtSetAllocHook(CleanupMemoryHook);
#endif
    const auto stopDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    io.stop();
    while (!io.done() && std::chrono::steady_clock::now() < stopDeadline)
    {
        CSystem::sleepPrecise(1);
    }
    const bool done = io.done() && std::chrono::steady_clock::now() < stopDeadline;
#if defined(_WIN32) && defined(_DEBUG)
    _CrtSetAllocHook(oldHook);
    s_cleanupRejectAfter = -1;
#endif
    io.uninit();
    CLEANUP_CHECK(done && !CSystem::fileExists(wide));
    // 覆盖通知先到/执行者先等待两种时序；每次生命周期独立，不保留后台线程。
    for (uint32_t round = 0; round < 16; ++round)
    {
        NetNativeFileIo idle;
        CLEANUP_CHECK(idle.init() == NI_OK);
        if ((round & 1U) != 0)
        {
            CSystem::sleepPrecise(1);
        }
        idle.stop();
        idle.stop();
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!idle.done() && std::chrono::steady_clock::now() < until)
        {
            CSystem::sleepPrecise(1);
        }
        CLEANUP_CHECK(idle.done() && std::chrono::steady_clock::now() < until);
        idle.uninit();
    }
    // 结果未consume前仍计入容量；执行者再快也不能使未消费结果无限增长。
    for (uint32_t mode = 0; mode < 2; ++mode)
    {
        NetWorkFilePools pools;
        const uint32_t capacity = mode == 0 ? 2048U : 128U;
        if (mode == 0)
        {
            pools.m_entries.initialCapacity = 2;
            pools.m_entries.maximumCapacity = capacity;
        }
        else
        {
            pools.m_bodies.m_classes[3].initialCapacity = 1;
            pools.m_bodies.m_classes[3].maximumCapacity = capacity;
        }
        CLEANUP_CHECK(NetNativeFileIo::configurePools(pools) == NI_OK);
        NetNativeFileIo bounded;
        CLEANUP_CHECK(bounded.init() == NI_OK);
        CLEANUP_CHECK(NetNativeFileIo::configurePools(pools) == NI_INVALID_STATE);
        std::vector<uint8_t> input(mode == 0 ? 0 : 65536, 0x53);
        for (uint32_t item = 0; item < capacity; ++item)
        {
            NetFileIoRequest queued = {};
            queued.operation = mode == 0 ? NET_FILE_IO_SIZE : NET_FILE_IO_WRITE;
            queued.file = UINT64_MAX;
            queued.size = static_cast<uint32_t>(input.size());
            queued.bytes = input.empty() ? nullptr : input.data();
            CLEANUP_CHECK(bounded.nextRequestId(queued.id) == NI_OK && queued.id == item + 1);
            CLEANUP_CHECK(bounded.submit(queued) == NI_OK);
        }
        NetFileIoRequest overflow = {};
        overflow.operation = mode == 0 ? NET_FILE_IO_SIZE : NET_FILE_IO_WRITE;
        overflow.size = static_cast<uint32_t>(input.size());
        overflow.bytes = input.empty() ? nullptr : input.data();
        CLEANUP_CHECK(bounded.nextRequestId(overflow.id) == NI_OK);
        CLEANUP_CHECK(bounded.submit(overflow) == NI_LIMIT_EXCEEDED);
        bounded.stop();
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!bounded.done() && std::chrono::steady_clock::now() < until)
        {
            CSystem::sleepPrecise(1);
        }
        CLEANUP_CHECK(bounded.done() && std::chrono::steady_clock::now() < until);
        for (uint32_t item = 0; item < capacity; ++item)
        {
            NetFileIoResult completed = {};
            CLEANUP_CHECK(bounded.peek(completed) == NI_READY && completed.id == item + 1);
            CLEANUP_CHECK(completed.result == NI_NOT_FOUND || completed.result == NI_CANCELLED);
            CLEANUP_CHECK(bounded.consume(completed.id) == NI_OK);
        }
        NetFileIoResult empty = {};
        CLEANUP_CHECK(bounded.peek(empty) == NI_NEED_MORE);
        CLEANUP_CHECK(bounded.submit(overflow) == NI_INVALID_STATE);
        bounded.uninit();
        CLEANUP_CHECK(NetNativeFileIo::configurePools(NetWorkFilePools()) == NI_OK);
    }
    CLEANUP_CHECK(fixture.finish());
    CLEANUP_CHECK(NativeFileFailureRegression(true));
    std::printf("Native file cleanup checks=%u PASS\n", checks);
    return true;
#undef CLEANUP_CHECK
}

static bool NativeFileFailureRegression(bool cleanup)
{
    bool allPassed = true;
    for (uint32_t failure = 1; failure <= 3; ++failure)
    {
        std::string directory;
        bool failed = false;
        bool threw = false;
        bool injected = false;
        try
        {
            failed = cleanup ? !NetNativeFileTestCases::cleanupAudit(failure, &directory, &injected) :
                NativeFileBasicAudit(failure, &directory, &injected) != 0;
        }
        catch (const std::runtime_error&)
        {
            threw = true;
            failed = true;
        }
        const bool absent = !directory.empty() && CSystem::canonicalPathUtf8(directory, true, true).empty();
        // 早于指定注入点的普通检查失败不能冒充所需的失败清理覆盖。
        const bool passed = injected && failed && threw == (failure == 3) && absent;
        std::printf("NATIVE_FIXTURE_EXIT cleanup=%u scenario=%u injected=%u %s\n", cleanup ? 1U : 0U, failure,
            injected ? 1U : 0U, passed ? "PASS" : "FAIL");
        allPassed = allPassed && passed;
        if (!absent && !directory.empty())
        {
            // 反例失败也只删除本次登记的固定素材；不递归，不掩盖已记录的失败。
            const char* names[] = {"new-parent/first.tmp", "second.tmp", "published.bin",
                "native-cleanup-清理.tmp"};
            for (size_t index = 0; index < 4; ++index)
            {
                CSystem::deleteFile(CStringManager::Utf8ToUnicode(CSystem::joinPath(directory, names[index])));
            }
            NetNativeFileTestCases::removeDirectory(CSystem::joinPath(directory, "new-parent"));
            NetNativeFileTestCases::removeDirectory(directory);
        }
    }
    return allPassed;
}

void NetNativeFileTestCases::temporary()
{
    if (NativeFileBasicAudit() != 0 || !NativeFileFailureRegression(false))
    {
        throw std::runtime_error("native file ownership failure");
    }
}

void NetNativeFileTestCases::cleanup()
{
    if (NetIsolatedTest::run("--isolated-native-cleanup", 25000) != 0)
    {
        throw std::runtime_error("native file cleanup failure");
    }
}