#include "NetServerLeaseTest.h"
// 私有测试类型避免替换同一测试程序内其他场景使用的正式SDK符号。
#define NetSenderServerLease NetServerLeaseUnderTest
#define NetSenderServerLeaseContext NetServerLeaseUnderTestContext
#define NetSenderServerLeaseRecord NetServerLeaseUnderTestRecord
#include "NetSender/NetSenderAPI.h"
#include "../../NetSender/NetSender/src/NetSenderServerLease.h"
#include "../../NetSender/NetSender/src/NetSenderGatewaySnapshot.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

std::string NetServerLeaseTestSystem::m_root;
uint32_t NetServerLeaseTestSystem::m_pid = 0;
std::map<uint32_t, uint64_t> NetServerLeaseTestSystem::m_live;
uint32_t NetServerLeaseTestSystem::m_unknown = 0;
uint64_t NetServerLeaseTestSystem::m_now = 0;
uint32_t NetServerLeaseTestSystem::m_sleeps = 0;
bool NetServerLeaseTestSystem::m_badSleep = false;
std::function<void()> NetServerLeaseTestSystem::m_onSleep;
uint32_t NetServerLeaseTestSystem::m_clockReads = 0;
uint32_t NetServerLeaseTestSystem::m_clockJumpAt = 0;
uint64_t NetServerLeaseTestSystem::m_clockValue = 0;
uint32_t NetServerLeaseTestSystem::m_delayedIdentity = 0;
uint32_t NetServerLeaseTestSystem::m_identityCost = 0;
std::function<void()> NetServerLeaseTestSystem::m_onClock;
std::function<void()> NetServerLeaseTestSystem::m_onOwnerCheck;
uint32_t NetServerLeaseTestSystem::m_clockActionAt = 0;

std::string NetServerLeaseTestSystem::sharedApplicationDataDirectory()
{
    return m_root;
}

uint32_t NetServerLeaseTestSystem::currentProcessPid()
{
    if (m_onOwnerCheck)
    {
        std::function<void()> action;
        action.swap(m_onOwnerCheck);
        action();
    }
    return m_pid;
}

bool NetServerLeaseTestSystem::processIdentity(uint32_t pid, uint64_t& birth)
{
    if (pid == m_delayedIdentity)
    {
        m_now += m_identityCost;
        m_identityCost = 0;
    }
    const auto found = m_live.find(pid);
    if (pid == m_unknown || found == m_live.end())
    {
        return false;
    }
    birth = found->second;
    return true;
}

int32_t NetServerLeaseTestSystem::processInstanceState(uint32_t pid, uint64_t birth)
{
    if (pid == 0 || birth == 0 || pid == m_unknown) { return -1; }
    uint64_t current = 0;
    return processIdentity(pid, current) && current == birth ? 1 : 0;
}

uint64_t NetServerLeaseTestSystem::monotonicMilliseconds()
{
    if (++m_clockReads == m_clockJumpAt)
    {
        m_now = m_clockValue;
    }
    if (m_clockReads == m_clockActionAt && m_onClock)
    {
        const std::function<void()> action = std::move(m_onClock);
        action();
    }
    return m_now;
}

void NetServerLeaseTestSystem::Sleep(uint32_t milliseconds)
{
    m_badSleep = m_badSleep || milliseconds != 1;
    ++m_sleeps;
    m_now += milliseconds;
    const std::function<void()> action = std::move(m_onSleep);
    if (action)
    {
        action();
    }
}

// 编译当前完整快照实现；实际文件和CAS不使用替身。
class NetServerLeaseSnapshotSystem : public CSystem
{
public:
    // 第二次读取 head 时已经取到 readOnce 的初值；下一次读之前由另一持有者发布真实 READY。
    // 设置后由另一写者在本次分配CAS前取得一个实际候选序号。
    static bool m_contendAllocation;
    static uint32_t m_untilRead;
    static std::function<void()> m_afterRead;
    /** 使用底层实际原子读，只在指定观察点交错一次完整发布。 */
    static bool readSharedAtomicFile(const std::vector<uint64_t>& state, uint32_t index, uint64_t& value)
    {
        const bool read = CSystem::readSharedAtomicFile(state, index, value);
        if (read && index == 0 && m_contendAllocation)
        {
            m_contendAllocation = false;
            uint64_t expected = value;
            if (CSystem::compareExchangeSharedAtomicFile(state, 0, expected, value + 1) != 1) { return false; }
        }
        if (read && index == 1 && m_untilRead != 0 && --m_untilRead == 0 && m_afterRead)
        {
            std::function<void()> once;
            once.swap(m_afterRead);
            once();
        }
        return read;
    }
};
bool NetServerLeaseSnapshotSystem::m_contendAllocation = false;
uint32_t NetServerLeaseSnapshotSystem::m_untilRead = 0;
std::function<void()> NetServerLeaseSnapshotSystem::m_afterRead;
#define CSystem NetServerLeaseSnapshotSystem
#include "../../NetSender/NetSender/src/NetSenderGatewaySnapshot.cpp"
#undef CSystem

// 只替换平台身份/时钟/根目录；事务与文件代码与正式SDK一致。
#define CSystem NetServerLeaseTestSystem
#include "../../NetSender/NetSender/src/NetSenderServerLease.cpp"
#undef CSystem

/** 独立构造40字节协议正文，不调用产品编码器
@param [in] serial,pid,birth,phase 要写入的四个完整字段
@return 固定magic和四个大端64位数
*/
static std::vector<uint8_t> ServerLeaseRecord(uint64_t serial, uint64_t pid, uint64_t birth, uint64_t phase)
{
    std::vector<uint8_t> bytes(40, 0);
    bytes[0] = 'N'; bytes[1] = 'S'; bytes[2] = 'L'; bytes[3] = '1';
    const uint64_t fields[] = {serial, pid, birth, phase};
    for (size_t field = 0; field < 4; ++field)
    {
        for (size_t index = 0; index < 8; ++index)
        {
            bytes[8 + field * 8 + index] = static_cast<uint8_t>(fields[field] >> (56 - index * 8));
        }
    }
    return bytes;
}

/** 在实际head上提交指定损坏或边界数据，作为输入注入而非伪造成功
@param [in] bytes 本例指定的完整正文
@return 已实际提交
*/
static bool ServerLeasePublish(const std::vector<uint8_t>& bytes)
{
    std::string boot;
    if (!CSystem::systemBootIdentity(boot))
    {
        return false;
    }
    const std::string directory = CSystem::joinPath(
        CSystem::joinPath(NetServerLeaseTestSystem::m_root, "xueyelingshuang/NetServerManager"), boot);
    NetSenderGatewaySnapshot writer;
    uint64_t head = 0, published = 0;
    return CSystem::createDirectoriesUtf8(directory) && writer.open(directory) && writer.head(head) &&
        writer.publish(head, bytes, published) == 1 && published > head;
}

bool NetServerLeaseTest::exercise(uint32_t scenario)
{
    typedef NetServerLeaseTestSystem System;
    const uint64_t birth = UINT64_C(0x8102030405060708);
    System::m_pid = 101;
    System::m_live[101] = birth;
    System::m_live[202] = birth + 1;
    NetSenderServerLease owner;
    NetSenderServerLease contender;
    int32_t found = 77;
    bool stopped = true;
    if (scenario == 5)
    {
        if (owner.acquire(false, 0) != 1 || !owner.setReady(true)) { return false; }
        bool asked = false;
        System::m_onOwnerCheck = [&]() {
            System::m_pid = 202;
            asked = contender.acquire(true, 0) == 0;
            System::m_pid = 101;
        };
        const bool revoked = owner.setReady(false);
        System::m_onOwnerCheck = std::function<void()>();
        if (!asked || !revoked || !owner.stopRequested(stopped) || !stopped || !owner.release() || !contender.release())
        {
            return false;
        }
    }
    if (scenario == 19)
    {
        bool published = false;
        bool existing = false;
        NetServerLeaseSnapshotSystem::m_contendAllocation = true;
        System::m_pid = 202;
        System::m_onSleep = [&]() {
            System::m_pid = 101;
            published = owner.acquire(false, 0) == 1 && owner.setReady(true);
            System::m_pid = 202;
        };
        const int32_t result = contender.acquire(false, 7, existing);
        NetServerLeaseSnapshotSystem::m_contendAllocation = false;
        System::m_onSleep = std::function<void()>();
        System::m_pid = 101;
        return result == 0 && existing && published && owner.release() && contender.release();
    }
    if (scenario == 18)
    {
        if (owner.acquire(false, 0) != 1) { return false; }
        bool published = false;
        NetServerLeaseSnapshotSystem::m_untilRead = 2;
        NetServerLeaseSnapshotSystem::m_afterRead = [&]() { published = owner.setReady(true); };
        const int32_t query = NetSenderServerLease::findReady(0, found);
        bool ok = published && query == NI_OK && found == 101 && owner.setReady(false);
        published = false;
        System::m_pid = 202;
        NetServerLeaseSnapshotSystem::m_untilRead = 2;
        NetServerLeaseSnapshotSystem::m_afterRead = [&]() {
            System::m_pid = 101;
            published = owner.setReady(true);
            System::m_pid = 202;
        };
        bool existing = false;
        ok = contender.acquire(false, 100, existing) == 0 && existing && published && ok;
        NetServerLeaseSnapshotSystem::m_afterRead = std::function<void()>();
        NetServerLeaseSnapshotSystem::m_untilRead = 0;
        System::m_pid = 101;
        return owner.release() && contender.release() && ok;
    }
    if (scenario == 17)
    {
        if (owner.acquire(false, 0) != 1 || !owner.setReady(true) || !owner.setReady(false)) { return false; }
        bool asked = false;
        System::m_onOwnerCheck = [&]() {
            System::m_pid = 202;
            asked = contender.acquire(true, 0) == 0;
            System::m_pid = 101;
        };
        const bool released = owner.release();
        System::m_onOwnerCheck = std::function<void()>();
        System::m_pid = 202;
        return asked && released && contender.acquire(false, 0) == 1 && contender.release();
    }
    if (scenario == 15)
    {
        if (owner.acquire(false, 0) != 1 || !owner.setReady(true)) { return false; }
        System::m_pid = 202;
        // 对应Manager预检前的第一次常驻观察；预检期间另一命令完成旧代到新代的交接。
        bool existing = false;
        if (contender.acquire(false, 0, existing) != 0 || !existing) { return false; }
        System::m_pid = 101;
        if (!owner.release()) { return false; }
        System::m_pid = 303;
        System::m_live[303] = birth + 2;
        NetSenderServerLease winner;
        if (winner.acquire(false, 0) != 1 || !winner.setReady(true)) { return false; }
        System::m_pid = 202;
        const bool rejected = contender.acquire(true, 7) == 0 && contender.acquire(true, 0) == 0;
        System::m_pid = 303;
        stopped = true;
        const bool unchanged = winner.stopRequested(stopped) && !stopped &&
            NetSenderServerLease::findReady(0, found) == NI_OK && found == 303;
        // 显式release后是独立的新启动请求，可观察并停止当前代，验证不是永久禁止复用对象。
        System::m_pid = 202;
        const bool reset = contender.release() && contender.acquire(true, 0) == 0;
        System::m_pid = 303;
        stopped = false;
        const bool requested = winner.stopRequested(stopped) && stopped;
        const bool released = winner.release();
        System::m_pid = 202;
        const bool acquired = contender.acquire(false, 0) == 1 && contender.release();
        return rejected && unchanged && reset && requested && released && acquired;
    }
    if ((scenario >= 12 && scenario <= 14) || scenario == 16)
    {
        if (scenario != 12 && scenario != 16 && owner.acquire(false, 0) != 1) { return false; }
        if (scenario == 13 && !owner.release()) { return false; }
        if (scenario == 14) { System::m_live.erase(101); }
        NetSenderServerLease winner;
        bool won = false;
        System::m_pid = 202;
        System::m_clockReads = 0;
        System::m_clockActionAt = 3;
        // 替换者已读取初始/释放/死亡旧代，但尚未提交资格；竞争者先完成实际CAS。
        System::m_onClock = [&winner, &won, birth]()
        {
            System::m_pid = 303;
            System::m_live[303] = birth + 2;
            won = winner.acquire(false, 0) == 1 && winner.setReady(true);
            System::m_pid = 202;
        };
        bool existing = false;
        const int32_t result = contender.acquire(scenario != 16, 7, existing);
        System::m_onClock = std::function<void()>();
        System::m_pid = 303;
        stopped = true;
        const bool unchanged = winner.stopRequested(stopped) && !stopped &&
            NetSenderServerLease::findReady(0, found) == NI_OK && found == 303;
        const bool released = winner.release();
        return won && result == 0 && existing == (scenario == 16) && unchanged && released;
    }
    if (scenario == 11)
    {
        for (uint32_t elapsed : {6U, 7U, 8U})
        {
            System::m_pid = 101;
            System::m_now = 0;
            if (owner.acquire(false, 0) != 1 || !owner.setReady(true)) { return false; }
            System::m_pid = 202;
            System::m_delayedIdentity = 101;
            System::m_identityCost = elapsed;
            const int32_t result = contender.acquire(true, 7);
            System::m_pid = 101;
            stopped = false;
            const bool checked = owner.stopRequested(stopped);
            const bool released = owner.release() && contender.release();
            if (result != 0 || !checked || stopped != (elapsed < 7) || !released)
            {
                return false;
            }
        }
        return true;
    }
    if (scenario == 10)
    {
        System::m_pid = UINT32_C(0x80000001);
        System::m_live[System::m_pid] = birth;
        return owner.acquire(false, 0) == NI_INVALID_STATE &&
            NetSenderServerLease::findReady(0, found) == NI_NOT_FOUND && found == 0;
    }
    if (scenario == 8)
    {
        for (uint32_t jump : {3U, 4U})
        {
            System::m_now = 0;
            System::m_clockReads = 0;
            System::m_clockJumpAt = jump;
            System::m_clockValue = 7;
            bool existing = true;
            if (owner.acquire(false, 7, existing) != 0 || existing ||
                NetSenderServerLease::findReady(0, found) != NI_NOT_FOUND || found != 0)
            {
                return false;
            }
            System::m_clockJumpAt = 0;
            System::m_pid = 202;
            if (contender.acquire(false, 0) != 1 || !contender.setReady(true)) { return false; }
            System::m_pid = 101;
            const bool pinned = owner.acquire(true, 0) == 0;
            System::m_pid = 202;
            if (!pinned || !contender.stopRequested(stopped) || stopped || !contender.release()) { return false; }
            System::m_pid = 101;
            if (!owner.release() || owner.acquire(false, 0) != 1 || !owner.release())
            {
                return false;
            }
        }
        System::m_now = 0;
        System::m_clockReads = 0;
        System::m_clockJumpAt = 4;
        System::m_clockValue = 100;
        return owner.acquire(false, 0) == 1 && owner.release();
    }
    if (scenario == 9)
    {
        std::string boot;
        if (!CSystem::systemBootIdentity(boot))
        {
            return false;
        }
        const std::string directory = CSystem::joinPath(
            CSystem::joinPath(System::m_root, "xueyelingshuang/NetServerManager"), boot);
        const std::string page = CSystem::joinPath(directory, "coordinator.bin");
        if (!CSystem::createDirectoriesUtf8(directory))
        {
            return false;
        }
        intptr_t file = CSystem::openFileHandle(page.c_str(), 2);
        const uint8_t wrong[3] = {1, 2, 3};
        const bool written = file != -1 && CSystem::writeFileHandle(file, 0, wrong, 3);
        const bool closed = CSystem::closeFileHandle(&file);
        std::vector<uint8_t> remained;
        if (!written || !closed || owner.acquire(false, 0) >= 0 ||
            NetSenderServerLease::findReady(0, found) != NI_INVALID_STATE || found != 0 ||
            !CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(page), 3, remained) ||
            remained != std::vector<uint8_t>(wrong, wrong + 3) || !owner.release() ||
            !CSystem::deleteFile(CStringManager::Utf8ToUnicode(page)) ||
            !ServerLeasePublish(ServerLeaseRecord(1, 101, birth, 2)))
        {
            return false;
        }
        NetSenderGatewaySnapshot view;
        uint64_t before = 0, after = 0;
        if (!view.open(directory, false) || !view.head(before) || before == 0 ||
            !CSystem::deleteFile(CStringManager::Utf8ToUnicode(CSystem::joinPath(
                directory, "snapshot-" + std::to_string(before) + ".bin"))))
        {
            return false;
        }
        return NetSenderServerLease::findReady(0, found) == NI_INVALID_STATE && found == 0 &&
            contender.acquire(false, 0) < 0 && view.head(after) && after == before;
    }
    if (scenario == 6)
    {
        const std::vector<std::vector<uint8_t>> bad = {
            {}, std::vector<uint8_t>(39, 0), std::vector<uint8_t>(41, 0),
            ServerLeaseRecord(0, 101, birth, 1), ServerLeaseRecord(1, 0, birth, 1),
            ServerLeaseRecord(1, 101, 0, 1), ServerLeaseRecord(1, 101, birth, 4),
            ServerLeaseRecord(1, UINT64_C(0x100000001), birth, 2)};
        for (const auto& input : bad)
        {
            NetSenderServerLease rejected;
            found = 77;
            if (!ServerLeasePublish(input) || rejected.acquire(false, 0) >= 0 ||
                NetSenderServerLease::findReady(0, found) != NI_INVALID_STATE || found != 0)
            {
                return false;
            }
        }
        if (!ServerLeasePublish(ServerLeaseRecord(UINT64_MAX, 0, 0, 0)) ||
            owner.acquire(false, 0) >= 0)
        {
            return false;
        }
        return NetSenderServerLease::findReady(-1, found) == NI_INVALID_ARGUMENT && found == 0;
    }
    if (owner.acquire(false, 0) != 1 || !owner.stopRequested(stopped) || stopped ||
        NetSenderServerLease::findReady(0, found) != NI_NOT_FOUND || found != 0 ||
        !owner.setReady(true) || NetSenderServerLease::findReady(101, found) != NI_OK || found != 101)
    {
        return false;
    }
    if (scenario == 0)
    {
        System::m_pid = 202;
        if (contender.acquire(false, 0) != 0 ||
            NetSenderServerLease::findReady(202, found) != NI_NOT_FOUND || found != 0 ||
            NetSenderServerLease::findReady(0, found) != NI_OK || found != 101)
        {
            return false;
        }
        System::m_pid = 101;
        return owner.setReady(false) && NetSenderServerLease::findReady(0, found) == NI_NOT_FOUND &&
            owner.release() && owner.release() && owner.acquire(false, 0) == 1 && owner.release();
    }
    if (scenario == 1)
    {
        if (!ServerLeasePublish(ServerLeaseRecord(UINT64_C(0x8000000000000001), 101, birth, 2)) ||
            owner.setReady(false) || owner.release() ||
            NetSenderServerLease::findReady(0, found) != NI_OK || found != 101)
        {
            return false;
        }
        System::m_live[101] = birth + UINT64_C(0x100000000);
        found = 77;
        if (NetSenderServerLease::findReady(101, found) != NI_NOT_FOUND || found != 0 ||
            contender.acquire(false, 0) != 1 || !contender.setReady(true) ||
            owner.setReady(true) || owner.release())
        {
            return false;
        }
        return contender.release();
    }
    if (scenario == 2)
    {
        System::m_pid = 202;
        System::m_unknown = 101;
        if (contender.acquire(false, 0) >= 0 ||
            NetSenderServerLease::findReady(0, found) != NI_INVALID_STATE || found != 0)
        {
            return false;
        }
        System::m_unknown = 0;
        if (contender.acquire(false, 0) != 0)
        {
            return false;
        }
        System::m_live.erase(101);
        return contender.acquire(false, 0) == 1 && contender.setReady(true) &&
            NetSenderServerLease::findReady(0, found) == NI_OK && found == 202 && contender.release();
    }
    System::m_pid = 202;
    if (scenario == 7)
    {
        NetSenderServerLease winner;
        bool switched = false;
        // 只在原替换者已发停止且开始等待后，才让新竞争者通过真实接口取得资格。
        System::m_onSleep = [&owner, &winner, &switched, birth]()
        {
            System::m_pid = 101;
            bool requested = false;
            switched = owner.stopRequested(requested) && requested && owner.release();
            System::m_pid = 303;
            System::m_live[303] = birth + 2;
            switched = switched && winner.acquire(false, 0) == 1 && winner.setReady(true);
            System::m_pid = 202;
        };
        const bool rejected = contender.acquire(true, 7) == 0;
        System::m_onSleep = std::function<void()>();
        System::m_pid = 303;
        return switched && rejected && winner.stopRequested(stopped) && !stopped &&
            NetSenderServerLease::findReady(0, found) == NI_OK && found == 303 && winner.release();
    }
    if (scenario == 5)
    {
        stopped = false;
        if (owner.setReady(false) || owner.stopRequested(stopped) || stopped || owner.release())
        {
            return false;
        }
    }
    const uint32_t wait = scenario == 4 ? 7 : 0;
    const uint32_t sleepsBefore = System::m_sleeps;
    const uint64_t started = System::m_now;
    if (contender.acquire(true, wait) != 0 || System::m_now - started != wait ||
        System::m_sleeps - sleepsBefore != wait || System::m_badSleep ||
        NetSenderServerLease::findReady(0, found) != NI_NOT_FOUND || found != 0)
    {
        return false;
    }
    System::m_pid = 101;
    if (!owner.stopRequested(stopped) || !stopped || owner.setReady(true) || !owner.setReady(false) ||
        !owner.release())
    {
        return false;
    }
    System::m_pid = 202;
    return contender.acquire(false, 0) == 1 && contender.stopRequested(stopped) && !stopped &&
        contender.setReady(true) && contender.release();
}

/** 删除本例创建并已无人映射的空目录
@param [in] path 本例已验证的绝对目录
@return 系统实际删除成功
*/
static bool ServerLeaseRemoveDirectory(const std::string& path)
{
#ifdef _WIN32
    return RemoveDirectoryW(CStringManager::Utf8ToUnicode(path).c_str()) != FALSE;
#else
    return rmdir(path.c_str()) == 0;
#endif
}

int NetServerLeaseTest::run(uint32_t scenario)
{
    typedef NetServerLeaseTestSystem System;
    System::m_root = CSystem::joinPath(CSystem::canonicalPathUtf8(".", false, true), "NetServerLease-" + CSystem::uuid(0));
    System::m_live.clear();
    System::m_unknown = 0;
    System::m_now = 0;
    System::m_sleeps = 0;
    System::m_badSleep = false;
    System::m_onSleep = std::function<void()>();
    System::m_clockReads = 0;
    System::m_clockJumpAt = 0;
    System::m_clockValue = 0;
    System::m_delayedIdentity = 0;
    System::m_identityCost = 0;
    System::m_onClock = std::function<void()>();
    System::m_clockActionAt = 0;
    if (!CSystem::createDirectoriesUtf8(System::m_root))
    {
        return 1;
    }
    bool passed = false;
    try
    {
        passed = exercise(scenario);
    }
    catch (...)
    {
        passed = false;
    }
    std::string boot;
    bool cleaned = CSystem::systemBootIdentity(boot);
    const std::string parent = CSystem::joinPath(System::m_root, "xueyelingshuang");
    const std::string role = CSystem::joinPath(parent, "NetServerManager");
    const std::string directory = CSystem::joinPath(role, boot);
    const std::vector<std::string> files = CSystem::findFilePath(directory);
    for (const auto& file : files)
    {
        cleaned = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && cleaned;
    }
    cleaned = ServerLeaseRemoveDirectory(directory) && cleaned;
    cleaned = ServerLeaseRemoveDirectory(role) && cleaned;
    cleaned = ServerLeaseRemoveDirectory(parent) && cleaned;
    cleaned = ServerLeaseRemoveDirectory(System::m_root) && cleaned;
    System::m_root.clear();
    std::printf("SERVER_LEASE scenario=%u passed=%u cleaned=%u\n", scenario, passed ? 1 : 0, cleaned ? 1 : 0);
    return passed && cleaned ? 0 : 1;
}

int NetServerLeaseTest::qualification()
{
    return run(0);
}

int NetServerLeaseTest::generations()
{
    return run(1);
}

int NetServerLeaseTest::recovery()
{
    return run(2);
}

int NetServerLeaseTest::replacement()
{
    return run(3);
}

int NetServerLeaseTest::deadline()
{
    return run(4);
}

int NetServerLeaseTest::stopping()
{
    return run(5) == 0 && run(17) == 0 && run(18) == 0 ? 0 : 1;
}

int NetServerLeaseTest::storage()
{
    return run(6);
}

int NetServerLeaseTest::lateReplacement()
{
    const int active = run(7);
    const int empty = run(12);
    const int released = run(13);
    const int dead = run(14);
    const int preflight = run(15);
    const int resident = run(16);
    const int preparing = run(19);
    return active == 0 && empty == 0 && released == 0 && dead == 0 && preflight == 0 && resident == 0 && preparing == 0 ? 0 : 1;
}

int NetServerLeaseTest::commitDeadline()
{
    const int acquired = run(8);
    const int replaced = run(11);
    return acquired == 0 && replaced == 0 ? 0 : 1;
}

int NetServerLeaseTest::missingStorage()
{
    return run(9);
}

int NetServerLeaseTest::callerPid()
{
    return run(10);
}

#undef NetSenderServerLeaseRecord
#undef NetSenderServerLeaseContext
#undef NetSenderServerLease