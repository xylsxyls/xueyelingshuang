#include "NetClientControlAtomicTest.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#include <thread>
#include <atomic>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <cerrno>
#endif

NetClientControlAtomicTest::NetClientControlAtomicTest() :
m_ownedMonitor(0),
m_ownedPid(0)
{

}

NetClientControlAtomicTest::~NetClientControlAtomicTest()
{
    if (!cleanup())
    {
        std::fputs("Atomic control fixture cleanup failed\n", stderr);
    }
}

bool NetClientControlAtomicTest::prepare()
{
    const std::string token = CSystem::uuid(0);
    const std::string base = CSystem::canonicalPathUtf8(".", false, true);
    if (token.empty() || base.empty())
    {
        return false;
    }
    const std::string directory = CSystem::joinPath(base, "AtomicControl-" + token);
#ifdef _WIN32
    if (!CreateDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str(), nullptr))
#else
    if (mkdir(directory.c_str(), 0700) != 0)
#endif
    {
        return false;
    }
    m_directory = directory;
    m_path = CSystem::joinPath(directory, "control.bin");
    return true;
}

bool NetClientControlAtomicTest::start(const std::string& mode, uint32_t actor)
{
    std::unique_ptr<NetTestProcess> process(new NetTestProcess);
    const std::string log = CSystem::joinPath(m_directory, CStringManager::Format("child-%u.log", actor));
    m_logs.push_back(log);
    if (mode == "open")
    {
        m_logs.push_back(m_path + CStringManager::Format(".ready-%u", actor));
    }
    m_children.push_back(std::move(process));
    return m_children.back()->start(CSystem::currentExecutablePathUtf8(),
        {"--atomic-control-child", m_path, mode, CStringManager::Format("%u", actor)}, log);
}

bool NetClientControlAtomicTest::finished()
{
    bool result = true;
    for (const auto& process : m_children)
    {
        int32_t code = -1;
        if (process->wait(10000, code) != 1 || code != 0 || process->waitTree(1000) != 1)
        {
            result = false;
        }
    }
    return result;
}

bool NetClientControlAtomicTest::waitValue(const std::vector<uint64_t>& state, uint32_t index, uint64_t value)
{
    const uint64_t start = CSystem::monotonicMilliseconds();
    for (;;)
    {
        uint64_t actual = 0;
        if (!NetClientAtomicAccess::read<CSystem>(state, index, actual, 0))
        {
            return false;
        }
        if (actual == value)
        {
            return true;
        }
        if (CSystem::monotonicMilliseconds() - start >= 5000)
        {
            return false;
        }
        CSystem::Sleep(1);
    }
}

bool NetClientControlAtomicTest::cleanup()
{
    if (m_ownedMonitor != 0)
    {
        int32_t code = 0;
        int32_t exited = CSystem::pollProcessMonitor(m_ownedMonitor, code);
        if (exited == 0)
        {
            // 仅测试失败兜底：结束本夹具直接创建且仍未回收的子进程。
#ifdef _WIN32
            TerminateProcess(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(m_ownedMonitor)), 91);
#else
            if (m_ownedPid != 0)
            {
                kill(static_cast<pid_t>(m_ownedPid), SIGKILL);
            }
#endif
            const uint64_t begin = CSystem::monotonicMilliseconds();
            while ((exited = CSystem::pollProcessMonitor(m_ownedMonitor, code)) == 0 &&
                CSystem::monotonicMilliseconds() - begin < 10000)
            {
                CSystem::Sleep(1);
            }
        }
        if (exited != 1)
        {
            return false;
        }
        CSystem::closeProcessMonitor(m_ownedMonitor);
        if (m_ownedMonitor != 0)
        {
            return false;
        }
        m_ownedPid = 0;
    }
    bool result = true;
    for (const auto& process : m_children)
    {
        if (!process->terminateTree())
        {
            result = false;
        }
    }
    if (!result)
    {
        return false;
    }
    m_children.clear();
    if (!NetClientAtomicAccess::close<CSystem>(m_state, 0))
    {
        return false;
    }
    for (const std::string& log : m_logs)
    {
        if (CSystem::fileExists(CStringManager::Utf8ToUnicode(log)) && !CSystem::deleteFile(CStringManager::Utf8ToUnicode(log)))
        {
            result = false;
        }
    }
    if (!m_path.empty() && CSystem::fileExists(CStringManager::Utf8ToUnicode(m_path)) &&
        !CSystem::deleteFile(CStringManager::Utf8ToUnicode(m_path)))
    {
        result = false;
    }
    if (result && !m_directory.empty())
    {
#ifdef _WIN32
        result = RemoveDirectoryW(CStringManager::Utf8ToUnicode(m_directory).c_str()) != 0;
#else
        result = rmdir(m_directory.c_str()) == 0;
#endif
    }
    if (result)
    {
        m_directory.clear();
        m_path.clear();
        m_logs.clear();
    }
    return result;
}

int NetClientControlAtomicTest::basic()
{
    NetClientControlAtomicTest test;
    if (!test.prepare() || !NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0))
    {
        return 1;
    }
    std::vector<uint64_t> other;
    bool ok = NetClientAtomicAccess::open<CSystem>(test.m_path, 32, other, 0);
    uint64_t value = 7;
    const uint64_t first = UINT64_C(0x8877665544332211);
    const uint64_t second = UINT64_C(0xfedcba9876543210);
    ok = ok && NetClientAtomicAccess::read<CSystem>(other, 0, value, 0) && value == 0;
    uint64_t expected = 0;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(test.m_state, 0, expected, first, 0) == 1;
    expected = 0;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(other, 0, expected, 9, 0) == 0 && expected == first;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(other, 0, expected, second, 0) == 1;
    expected = first;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(test.m_state, 0, expected, 0, 0) == 0 && expected == second;
    const uint64_t full = UINT64_C(0x1122334489abcdef);
    uint64_t compareHigh = 0;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(test.m_state, 1, compareHigh, full, 0) == 1;
    compareHigh = UINT64_C(0xaabbccdd89abcdef);
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(other, 1, compareHigh, 9, 0) == 0 &&
        compareHigh == full && NetClientAtomicAccess::read<CSystem>(test.m_state, 1, value, 0) && value == full;
    const bool closedFirst = NetClientAtomicAccess::close<CSystem>(test.m_state, 0);
    ok = ok && closedFirst && test.m_state.empty() &&
        NetClientAtomicAccess::read<CSystem>(other, 0, value, 0) && value == second;
    const bool closedSecond = NetClientAtomicAccess::close<CSystem>(other, 0);
    ok = ok && closedSecond && NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0) &&
        NetClientAtomicAccess::read<CSystem>(test.m_state, 0, value, 0) && value == second;
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::contention()
{
    NetClientControlAtomicTest test;
    if (!test.prepare() || !NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0))
    {
        return 1;
    }
    bool ok = true;
    for (uint32_t actor = 0; actor < 3 && ok; ++actor)
    {
        ok = test.start("add", actor);
    }
    for (uint32_t actor = 0; actor < 3 && ok; ++actor)
    {
        ok = waitValue(test.m_state, 2 + actor, 1);
    }
    uint64_t expected = 0;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(test.m_state, 1, expected, 1, 0) == 1;
    const bool done = test.finished();
    uint64_t total = 0;
    ok = ok && done && NetClientAtomicAccess::read<CSystem>(test.m_state, 0, total, 0) && total == 3000;
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::publication()
{
    NetClientControlAtomicTest test;
    if (!test.prepare() || !NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0))
    {
        return 1;
    }
    bool ok = test.start("publish", 0) && waitValue(test.m_state, 18, 1);
    uint64_t published = 7;
    ok = ok && NetClientAtomicAccess::read<CSystem>(test.m_state, 1, published, 0) && published == 0;
    uint64_t expected = 0;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(test.m_state, 19, expected, 1, 0) == 1 &&
        waitValue(test.m_state, 1, 1);
    for (uint32_t i = 2; i < 18 && ok; ++i)
    {
        uint64_t value = 0;
        ok = NetClientAtomicAccess::read<CSystem>(test.m_state, i, value, 0) &&
            value == UINT64_C(0xf0e1d2c300000000) + i;
    }
    expected = 0;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(test.m_state, 0, expected, 1, 0) == 1;
    const bool done = test.finished();
    const bool cleaned = test.cleanup();
    return ok && done && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::creation()
{
    for (uint32_t variant = 0; variant < 3; ++variant)
    {
        NetClientControlAtomicTest test;
        if (!test.prepare())
        {
            return 1;
        }
        if (variant == 1)
        {
            intptr_t handle = CSystem::openFileHandle(test.m_path.c_str(), 2);
            if (handle == -1 || !CSystem::closeFileHandle(&handle))
            {
                return 1;
            }
        }
        if (variant == 2)
        {
            if (!NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0))
            {
                return 1;
            }
            uint64_t expected = 0;
            if (NetClientAtomicAccess::exchange<CSystem>(test.m_state, 7, expected, 123, 0) != 1 ||
                !NetClientAtomicAccess::close<CSystem>(test.m_state, 0))
            {
                return 1;
            }
            const std::string alias = test.m_path + ".published-alias";
            test.m_logs.push_back(alias);
#ifdef _WIN32
            if (!CreateHardLinkW(CStringManager::Utf8ToUnicode(alias).c_str(),
                CStringManager::Utf8ToUnicode(test.m_path).c_str(), nullptr))
#else
            if (link(test.m_path.c_str(), alias.c_str()) != 0)
#endif
            {
                return 1;
            }
        }
        bool ok = true;
        for (uint32_t actor = 0; actor < 3 && ok; ++actor)
        {
            ok = test.start(variant == 1 ? "reject" : "open", actor);
        }
        if (variant != 1)
        {
            // 屏障文件独立于被测映射，所有子进程到达后才允许首次打开。
            const uint64_t start = CSystem::monotonicMilliseconds();
            for (uint32_t actor = 0; actor < 3 && ok; ++actor)
            {
                const std::string ready = test.m_path + CStringManager::Format(".ready-%u", actor);
                while (!CSystem::plainFileUtf8(ready))
                {
                    int32_t code = -1;
                    if (test.m_children[actor]->poll(code) != 0 ||
                        CSystem::monotonicMilliseconds() - start >= 5000)
                    {
                        ok = false;
                        break;
                    }
                    CSystem::Sleep(1);
                }
            }
            const std::string go = test.m_path + ".go";
            test.m_logs.push_back(go);
            if (ok)
            {
                intptr_t file = CSystem::openFileHandle(go.c_str(), 2);
                ok = file != -1 && CSystem::closeFileHandle(&file);
            }
        }
        const bool done = test.finished();
        ok = ok && done;
        if (variant == 1)
        {
            uint64_t bytes = 7, stamp = 0;
            ok = ok && !NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0) &&
                test.m_state.empty() && CSystem::fileStampUtf8(test.m_path, &bytes, &stamp) && bytes == 0;
        }
        else
        {
            ok = ok && NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0);
        }
        for (uint32_t actor = 0; actor < 3 && ok && variant != 1; ++actor)
        {
            uint64_t value = 0;
            ok = NetClientAtomicAccess::read<CSystem>(test.m_state, actor, value, 0) &&
                value == UINT64_C(0x1234567800000000) + actor + 1;
        }
        if (variant == 2 && ok)
        {
            uint64_t value = 0;
            ok = NetClientAtomicAccess::read<CSystem>(test.m_state, 7, value, 0) && value == 123;
        }
        const bool cleaned = test.cleanup();
        if (!ok || !cleaned)
        {
            return 1;
        }
    }
    return 0;
}

int NetClientControlAtomicTest::rejection()
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    bool ok = !NetClientAtomicAccess::open<CSystem>(test.m_path, 0, test.m_state, 0) && test.m_state.empty() &&
        !CSystem::fileExists(CStringManager::Utf8ToUnicode(test.m_path));
    ok = ok && NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0) &&
        !NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0);
    std::vector<uint64_t> other;
    ok = ok && !NetClientAtomicAccess::open<CSystem>(test.m_path, 31, other, 0) && other.empty();
    uint64_t value = UINT64_C(0x1212121212121212);
    ok = ok && !NetClientAtomicAccess::read<CSystem>(test.m_state, 32, value, 0) &&
        value == UINT64_C(0x1212121212121212);
    uint64_t expected = UINT64_C(0x1234567887654321);
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(test.m_state, 32, expected, 1, 0) == -1 &&
        expected == UINT64_C(0x1234567887654321) &&
        NetClientAtomicAccess::read<CSystem>(test.m_state, 0, value, 0) && value == 0;
    const bool closed = NetClientAtomicAccess::close<CSystem>(test.m_state, 0);
    ok = ok && closed && NetClientAtomicAccess::close<CSystem>(test.m_state, 0);
    value = UINT64_C(0x8765432112345678);
    ok = ok && !NetClientAtomicAccess::read<CSystem>(test.m_state, 0, value, 0) &&
        value == UINT64_C(0x8765432112345678) &&
        NetClientAtomicAccess::exchange<CSystem>(test.m_state, 0, expected, 1, 0) == -1 &&
        expected == UINT64_C(0x1234567887654321);
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::child(const std::string& path, const std::string& mode, uint32_t actor)
{
    if (actor > 2 || (mode != "add" && mode != "publish" && mode != "open" && mode != "reject" && mode != "boot") ||
        CSystem::canonicalPathUtf8(CSystem::GetName(path, 4), false, true).empty())
    {
        return 2;
    }
    if (mode == "boot")
    {
        std::string identity;
        const std::string output = path + CStringManager::Format(".boot-%u", actor);
        if (!NetClientAtomicAccess::boot<CSystem>(identity, 0) || identity.size() != 32)
        {
            return 1;
        }
        intptr_t file = CSystem::openFileHandle(output.c_str(), 2);
        const bool written = file != -1 && CSystem::writeFileHandle(file, 0,
            reinterpret_cast<const uint8_t*>(identity.data()), static_cast<uint32_t>(identity.size()));
        const bool closed = CSystem::closeFileHandle(&file);
        return written && closed ? 0 : 1;
    }
    if (mode == "open")
    {
        const std::string ready = path + CStringManager::Format(".ready-%u", actor);
        const std::string go = path + ".go";
        intptr_t file = CSystem::openFileHandle(ready.c_str(), 2);
        if (file == -1 || !CSystem::closeFileHandle(&file))
        {
            return 1;
        }
        const uint64_t start = CSystem::monotonicMilliseconds();
        while (!CSystem::plainFileUtf8(go))
        {
            if (CSystem::monotonicMilliseconds() - start >= 5000)
            {
                return 1;
            }
            CSystem::Sleep(1);
        }
    }
    std::vector<uint64_t> state;
    const bool opened = NetClientAtomicAccess::open<CSystem>(path, 32, state, 0);
    if (mode == "reject")
    {
        const bool rejected = !opened && state.empty();
        NetClientAtomicAccess::close<CSystem>(state, 0);
        return rejected ? 0 : 1;
    }
    if (!opened)
    {
        return 1;
    }
    bool ok = true;
    uint64_t expected = 0;
    if (mode == "open")
    {
        ok = NetClientAtomicAccess::exchange<CSystem>(state, actor, expected,
            UINT64_C(0x1234567800000000) + actor + 1, 0) == 1;
    }
    else if (mode == "add")
    {
        ok = NetClientAtomicAccess::exchange<CSystem>(state, 2 + actor, expected, 1, 0) == 1 &&
            waitValue(state, 1, 1);
        const uint64_t start = CSystem::monotonicMilliseconds();
        for (uint32_t i = 0; i < 1000 && ok; ++i)
        {
            uint64_t value = 0;
            ok = NetClientAtomicAccess::read<CSystem>(state, 0, value, 0);
            while (ok)
            {
                const int32_t changed = NetClientAtomicAccess::exchange<CSystem>(state, 0, value, value + 1, 0);
                if (changed == 1)
                {
                    break;
                }
                if (changed < 0 || CSystem::monotonicMilliseconds() - start >= 5000)
                {
                    ok = false;
                    break;
                }
                CSystem::Sleep(1);
            }
        }
    }
    else
    {
        for (uint32_t i = 2; i < 18 && ok; ++i)
        {
            if (i == 10)
            {
                expected = 0;
                ok = NetClientAtomicAccess::exchange<CSystem>(state, 18, expected, 1, 0) == 1 &&
                    waitValue(state, 19, 1);
            }
            expected = 0;
            ok = ok && NetClientAtomicAccess::exchange<CSystem>(state, i, expected,
                UINT64_C(0xf0e1d2c300000000) + i, 0) == 1;
        }
        expected = 0;
        ok = ok && NetClientAtomicAccess::exchange<CSystem>(state, 1, expected, 1, 0) == 1 &&
            waitValue(state, 0, 1);
    }
    const bool closed = NetClientAtomicAccess::close<CSystem>(state, 0);
    return ok && closed ? 0 : 1;
}

int NetClientControlAtomicTest::bootIdentity()
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    std::string first;
    std::string second;
    bool ok = NetClientAtomicAccess::boot<CSystem>(first, 0) && first.size() == 32 &&
        first.find_first_not_of("0123456789abcdef") == std::string::npos &&
        first.find_first_not_of('0') != std::string::npos &&
        NetClientAtomicAccess::boot<CSystem>(second, 0) && first == second;
    for (uint32_t actor = 0; actor < 3 && ok; ++actor)
    {
        test.m_logs.push_back(test.m_path + CStringManager::Format(".boot-%u", actor));
        ok = test.start("boot", actor);
    }
    ok = test.finished() && ok;
    for (uint32_t actor = 0; actor < 3 && ok; ++actor)
    {
        const std::string output = test.m_path + CStringManager::Format(".boot-%u", actor);
        intptr_t file = CSystem::openFileHandle(output.c_str(), 1);
        uint64_t length = 0;
        uint32_t received = 0;
        uint8_t bytes[32] = {};
        ok = file != -1 && CSystem::fileHandleSize(file, &length) && length == sizeof(bytes) &&
            CSystem::readFileHandle(file, 0, bytes, sizeof(bytes), &received) && received == sizeof(bytes) &&
            std::string(reinterpret_cast<const char*>(bytes), sizeof(bytes)) == first;
        ok = CSystem::closeFileHandle(&file) && ok;
    }
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}
int NetClientControlAtomicTest::ownedChild()
{
    NetClientControlAtomicTest test;
    if (!test.prepare() || !CSystem::openSharedAtomicFile(test.m_path, 8, test.m_state))
    {
        return 1;
    }
    bool paths = CSystem::pathEntryStateUtf8(test.m_path) == 1 &&
        CSystem::pathEntryStateUtf8(test.m_path + ".missing") == 0 &&
        CSystem::pathEntryStateUtf8(std::string()) == -1 &&
        CSystem::pathEntryStateUtf8(std::string("a") + char(0)) == -1;
    const std::string unicodePath = CSystem::joinPath(test.m_directory,
        CStringManager::UnicodeToUtf8(L"目录 路径.bin"));
    std::vector<uint64_t> unicodeState;
    paths = CSystem::openSharedAtomicFile(unicodePath, 8, unicodeState) &&
        CSystem::pathEntryStateUtf8(unicodePath) == 1 && paths;
    paths = CSystem::closeSharedAtomicFile(unicodeState) && paths;
    test.m_logs.push_back(unicodePath);
    uint64_t parsed = 99;
    bool numbers = CStringManager::parseUnsigned64("18446744073709551615", parsed) && parsed == UINT64_MAX;
    for (const std::string& invalid : {std::string(), std::string("18446744073709551616"),
        std::string("-1"), std::string("+1"), std::string(" 1"), std::string("1 "),
        std::string("1x"), std::string("1\0", 2)})
    {
        parsed = UINT64_C(0xfedcba9876543210);
        numbers = !CStringManager::parseUnsigned64(invalid, parsed) &&
            parsed == UINT64_C(0xfedcba9876543210) && numbers;
    }
    numbers = CStringManager::parseUnsigned64("0001", parsed) && parsed == 1 && numbers;
    uint32_t pid = 123;
    uint64_t monitor = 123;
    const bool rejected = CSystem::startChildProcess("relative-missing", {}, pid, monitor) != 0 && pid == 0 && monitor == 0;
    bool ok = paths && numbers && rejected;
    const std::string text = CStringManager::UnicodeToUtf8(L"路径 空格\\\\尾部\\\"quote\\\\");
#ifndef _WIN32
    // 让一个高位普通文件描述符可继承，子进程必须隔离它，父进程仍可使用原描述符。
    const int source = open(test.m_path.c_str(), O_RDONLY);
    const int witness = source < 0 ? -1 : fcntl(source, F_DUPFD, 64);
    if (source >= 0) { close(source); }
    uint64_t slot = 0;
    ok = witness >= 64 && CSystem::compareExchangeSharedAtomicFile(test.m_state, 6, slot,
        static_cast<uint64_t>(witness)) == 1 && ok;
#endif
    const uint32_t error = CSystem::startChildProcess(CSystem::currentExecutablePathUtf8(),
        {"--owned-child", test.m_path, text}, test.m_ownedPid, test.m_ownedMonitor);
#ifndef _WIN32
    ok = witness >= 64 && fcntl(witness, F_GETFD) == 0 && ok;
    if (witness >= 0) { close(witness); }
#endif
    pid = test.m_ownedPid;
    monitor = test.m_ownedMonitor;
    ok = error == 0 && pid != 0 && monitor != 0 && ok;
    if (!ok)
    {
        std::fprintf(stderr, "owned child create failed: error=%u pid=%u\n", error, pid);
    }
    int32_t code = 999;
    if (monitor != 0)
    {
        ok = CSystem::pollProcessMonitor(monitor, code) == 0 && code == 0 && ok;
        uint64_t expected = 0;
        ok = CSystem::compareExchangeSharedAtomicFile(test.m_state, 0, expected, 1) == 1 && ok;
        const uint64_t begin = CSystem::monotonicMilliseconds();
        int32_t exited = 0;
        while ((exited = CSystem::pollProcessMonitor(monitor, code)) == 0 &&
            CSystem::monotonicMilliseconds() - begin < 10000)
        {
            CSystem::Sleep(1);
        }
        if (exited != 1 || code != 37)
        {
            std::fprintf(stderr, "owned child completion failed: state=%d code=%d\n", exited, code);
        }
        ok = exited == 1 && code == 37 && ok;
        code = 999;
        ok = CSystem::pollProcessMonitor(monitor, code) == 1 && code == 37 && ok;
        if (exited == 1)
        {
            CSystem::closeProcessMonitor(test.m_ownedMonitor);
        }
        ok = test.m_ownedMonitor == 0 && ok;
    }
#ifdef _WIN32
    std::fprintf(stdout, "ambient Windows Job state=%d; named Job boundaries are tested separately\n",
        CSystem::windowsProcessJobState());
    for (const std::string& mode : {"plain", "allow", "deny", "nested"})
    {
        if (test.m_ownedMonitor != 0)
        {
            ok = false;
            break;
        }
        const uint32_t error = CSystem::startChildProcess(CSystem::currentExecutablePathUtf8(),
            {"--job-child", mode}, test.m_ownedPid, test.m_ownedMonitor, true);
        int32_t code = -1, status = 0;
        const uint64_t begin = CSystem::monotonicMilliseconds();
        while (error == 0 && (status = CSystem::pollProcessMonitor(test.m_ownedMonitor, code)) == 0 &&
            CSystem::monotonicMilliseconds() - begin < 10000)
        {
            CSystem::Sleep(1);
        }
        const bool passed = error == 0 && status == 1 && code == 0;
        std::fprintf(stdout, "child job boundary %s: error=%u state=%d exit=%d\n",
            mode.c_str(), error, status, code);
        ok = passed && ok;
        if (status == 1)
        {
            CSystem::closeProcessMonitor(test.m_ownedMonitor);
        }
    }
#endif
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::ownedChildEntry(const std::string& path, const std::string& text)
{
    if (text != CStringManager::UnicodeToUtf8(L"路径 空格\\\\尾部\\\"quote\\\\"))
    {
        return 2;
    }
    std::vector<uint64_t> state;
    if (!CSystem::openSharedAtomicFile(path, 8, state))
    {
        return 2;
    }
    bool isolated = true;
#ifndef _WIN32
    uint64_t descriptor = 0;
    isolated = CSystem::readSharedAtomicFile(state, 6, descriptor) && descriptor >= 64 && descriptor <= INT32_MAX &&
        fcntl(static_cast<int>(descriptor), F_GETFD) == -1 && errno == EBADF;
#endif
    const bool released = waitValue(state, 0, 1);
    const bool closed = CSystem::closeSharedAtomicFile(state);
    return released && closed && isolated ? 37 : 1;
}

int NetClientControlAtomicTest::jobChildEntry(const std::string& mode, const std::string& job)
{
#ifdef _WIN32
    if (mode == "probe")
    {
        if (job.empty())
        {
            BOOL assigned = FALSE;
            if (!IsProcessInJob(GetCurrentProcess(), nullptr, &assigned) ||
                CSystem::windowsProcessJobState() != (assigned ? 1 : 0))
            {
                return 1;
            }
            return assigned ? 64 : 37;
        }
        HANDLE target = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, CStringManager::Utf8ToUnicode(job).c_str());
        BOOL assigned = FALSE;
        const bool queried = target && IsProcessInJob(GetCurrentProcess(), target, &assigned);
        if (target) { CloseHandle(target); }
        return !queried ? 1 : assigned ? 64 : 37;
    }
    const int32_t ambient = CSystem::windowsProcessJobState();
    if (ambient < 0)
    {
        return 81;
    }
    const std::string name = "Local\\NetClientJobTest-" + CSystem::uuid(0);
    HANDLE outer = nullptr, inner = nullptr;
    bool configured = mode == "plain";
    if (mode == "allow" || mode == "deny" || mode == "nested")
    {
        outer = CreateJobObjectW(nullptr, CStringManager::Utf8ToUnicode(name).c_str());
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
        limits.BasicLimitInformation.LimitFlags = mode == "allow" ? JOB_OBJECT_LIMIT_BREAKAWAY_OK : 0;
        configured = outer && SetInformationJobObject(outer, JobObjectExtendedLimitInformation,
            &limits, sizeof(limits)) && AssignProcessToJobObject(outer, GetCurrentProcess()) &&
            CSystem::windowsProcessJobState() == 1;
        if (mode == "nested" && configured)
        {
            inner = CreateJobObjectW(nullptr, nullptr);
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_BREAKAWAY_OK;
            configured = inner && SetInformationJobObject(inner, JobObjectExtendedLimitInformation,
                &limits, sizeof(limits)) && AssignProcessToJobObject(inner, GetCurrentProcess());
        }
    }
    NetClientControlAtomicTest owner;
    uint32_t error = ERROR_INVALID_STATE;
    if (configured)
    {
        error = CSystem::startChildProcess(CSystem::currentExecutablePathUtf8(),
            {"--job-child", "probe", mode == "plain" ? "" : name}, owner.m_ownedPid, owner.m_ownedMonitor, true);
    }
    int32_t status = 0, code = -1;
    const uint64_t begin = CSystem::monotonicMilliseconds();
    while (error == 0 && (status = CSystem::pollProcessMonitor(owner.m_ownedMonitor, code)) == 0 &&
        CSystem::monotonicMilliseconds() - begin < 10000)
    {
        CSystem::Sleep(1);
    }
    const bool allowed = mode == "plain" || mode == "allow";
    const bool result = configured && (allowed ?
        (error == 0 && status == 1 && (code == 37 || (mode == "plain" && ambient == 1 && code == 64))) ||
            (mode == "plain" && ambient == 1 && error == ERROR_ACCESS_DENIED) :
        error == ERROR_ACCESS_DENIED || (mode == "nested" && error == 0 && status == 1 && code == 64));
    if (status == 1)
    {
        CSystem::closeProcessMonitor(owner.m_ownedMonitor);
    }
    if (inner) { CloseHandle(inner); }
    if (outer) { CloseHandle(outer); }
    return result ? 0 : (!configured ? 82 : error != 0 ? 83 : status != 1 ? 84 : 85);
#else
    (void)mode;
    (void)job;
    return 1;
#endif
}

int NetClientControlAtomicTest::publicationSharing()
{
#ifdef _WIN32
    NetClientControlAtomicTest test;
    if (!test.prepare()) { return 1; }
    const uint64_t expected = UINT64_C(0x89112233fedcba98);
    const uint64_t values[2] = {expected, 0};
    intptr_t file = CSystem::openFileHandle(test.m_path.c_str(), 2);
    if (file == -1) { return 1; }
    const bool written = CSystem::writeFileHandle(file, 0, reinterpret_cast<const uint8_t*>(values), sizeof(values));
    const bool closed = CSystem::closeFileHandle(&file);
    if (!written || !closed) { return 1; }
    const std::wstring path = CStringManager::Utf8ToUnicode(test.m_path);
    // 重命名完成但发布句柄未关闭时，目标已经完整可见且仍有DELETE访问；保持同一真实系统状态。
    HANDLE publishing = CreateFileW(path.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (publishing == INVALID_HANDLE_VALUE) { return 1; }
    std::unique_ptr<void, decltype(&::CloseHandle)> publication(publishing, &::CloseHandle);
    std::atomic<bool> entered(false);
    bool opened = false;
    /** 在实际发布句柄关闭前进入公开打开接口；主线程只释放句柄，不代替被测调用重试 */
    std::thread opener([&]() {
        entered.store(true, std::memory_order_release);
        opened = CSystem::openSharedAtomicFile(test.m_path, 2, test.m_state, false);
    });
    while (!entered.load(std::memory_order_acquire)) { CSystem::Sleep(1); }
    CSystem::Sleep(50);
    publication.reset();
    opener.join();
    uint64_t actual = 0;
    bool ok = opened && CSystem::readSharedAtomicFile(test.m_state, 0, actual) && actual == expected;
    // 打开成功后仍禁止删除后备文件，不能为避开启动冲突放宽FILE_SHARE_DELETE。
    const BOOL removed = DeleteFileW(path.c_str());
    const DWORD removeError = GetLastError();
    ok = !removed && removeError == ERROR_SHARING_VIOLATION && ok;
    ok = CSystem::closeSharedAtomicFile(test.m_state) && ok;
    publishing = CreateFileW(path.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (publishing == INVALID_HANDLE_VALUE) { return 1; }
    publication.reset(publishing);
    const uint64_t begin = CSystem::monotonicMilliseconds();
    const bool persistent = CSystem::openSharedAtomicFile(test.m_path, 2, test.m_state, false);
    const uint64_t elapsed = CSystem::monotonicMilliseconds() - begin;
    ok = !persistent && test.m_state.empty() && elapsed >= 900 && elapsed < 5000 && ok;
    publication.reset();
    ok = CSystem::openSharedAtomicFile(test.m_path, 2, test.m_state, false) &&
        CSystem::readSharedAtomicFile(test.m_state, 0, actual) && actual == expected && ok;
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
#else
    return 1;
#endif
}