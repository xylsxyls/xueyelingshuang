#include "NetClientSupervisorTest.h"
#include "NetClientControlAtomicTest.h"
#include "../../NetSender/NetSender/src/NetSenderGatewaySnapshot.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#include <cstring>

int NetClientControlAtomicTest::snapshotBasic()
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    NetSenderGatewaySnapshot first;
    NetSenderGatewaySnapshot second;
    uint64_t head = 99;
    std::vector<uint8_t> data(1, 99);
    bool ok = first.open(test.m_directory) && second.open(test.m_directory) &&
        !first.open(test.m_directory) && first.read(head, data) && head == 0 && data.empty();
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "coordinator.bin"));
    std::vector<uint8_t> body(257);
    for (size_t i = 0; i < body.size(); ++i)
    {
        body[i] = static_cast<uint8_t>(i);
    }
    uint64_t published = 88;
    ok = ok && first.publish(head, body, published) == 1 && published != 0;
    const uint64_t initial = published;
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "snapshot-" + std::to_string(initial) + ".bin"));
#ifdef _WIN32
    NetClientSupervisorTestSystem::m_failNextBodyFlush = true;
    uint64_t untouched = 77;
    ok = ok && first.publish(initial, {}, untouched) == -1 && untouched == 77 &&
        !NetClientSupervisorTestSystem::m_failNextBodyFlush && second.read(head, data) &&
        head == initial && data == body;
    NetClientSupervisorTestSystem::m_failNextBodyFlush = false;
#endif
    intptr_t reader = -1;
    NetClientSupervisorTestSystem::m_snapshotReader = &reader;
    ok = ok && second.read(head, data) && head == initial && data == body;
    NetClientSupervisorTestSystem::m_snapshotReader = nullptr;
    ok = ok && reader != -1;
    uint64_t unchanged = 77;
    ok = ok && second.publish(0, std::vector<uint8_t>(1, 3), unchanged) == 0 && unchanged == 77 &&
        second.read(head, data) && head == initial && data == body;
    ok = ok && second.publish(head, std::vector<uint8_t>(), published) == 1 && published > initial;
    // 旧句柄仍能读原快照。最后一个句柄关闭后，已被替换的路径须自动回收。
    uint8_t firstByte = 0;
    uint32_t received = 0;
    ok = ok && CSystem::readFileHandle(reader, 0, &firstByte, 1, &received) && received == 1 && firstByte == 'N';
    const bool closedReader = CSystem::closeFileHandle(&reader);
    ok = ok && closedReader && CSystem::pathEntryStateUtf8(test.m_logs.back()) == 0;
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "snapshot-" + std::to_string(published) + ".bin"));
    ok = ok && first.close() && first.open(test.m_directory) && first.read(head, data) &&
        head == published && data.empty();
    // 模拟写者已发布新head，还没删除旧文件就退出；新打开的写者只回收更老的规范文件。
    const std::string old = CSystem::joinPath(test.m_directory, "snapshot-" + std::to_string(initial) + ".bin");
    const std::string other = CSystem::joinPath(test.m_directory, "snapshot-01.bin");
    const std::string future = CSystem::joinPath(test.m_directory, "snapshot-" + std::to_string(published + 2) + ".bin");
    for (const std::string& name : {old, other, future})
    {
        intptr_t file = CSystem::openFileHandle(name.c_str(), 2);
        ok = file != -1 && CSystem::closeFileHandle(&file) && ok;
        test.m_logs.push_back(name);
    }
    ok = ok && first.publish(head, body, published) == 1 && CSystem::pathEntryStateUtf8(old) == 0 &&
        CSystem::pathEntryStateUtf8(other) == 1 && CSystem::pathEntryStateUtf8(future) == 1 &&
        second.read(head, data) && head == published && data == body;
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "snapshot-" + std::to_string(published) + ".bin"));
    const bool closed = first.close() && second.close();
    const bool cleaned = test.cleanup();
    return ok && closed && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::snapshotCorruption()
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    NetSenderGatewaySnapshot store;
    bool ok = store.open(test.m_directory);
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "coordinator.bin"));
    uint64_t published = 0;
    const std::vector<uint8_t> original(17, 0x5a);
    ok = ok && store.publish(0, original, published) == 1;
    const std::string path = CSystem::joinPath(test.m_directory, "snapshot-" + std::to_string(published) + ".bin");
    test.m_logs.push_back(path);
    std::vector<uint8_t> file(41);
    intptr_t handle = CSystem::openFileHandle(path.c_str(), 1);
    uint32_t received = 0;
    ok = ok && handle != -1 && CSystem::readFileHandle(handle, 0, file.data(),
        static_cast<uint32_t>(file.size()), &received) && received == file.size();
    ok = CSystem::closeFileHandle(&handle) && ok;
    // 独立检查固定文件头、64位大端代次和正文长度，不调用生产编解码函数。
    ok = ok && std::memcmp(file.data(), "NGS1\0\0\0\0", 8) == 0 &&
        file[8] == 0 && file[14] == 0 && file[15] == published &&
        file[16] == 0 && file[22] == 0 && file[23] == 17;
    for (uint32_t fault = 0; fault < 3 && ok; ++fault)
    {
        ok = CSystem::deleteFile(CStringManager::Utf8ToUnicode(path));
        if (fault != 0)
        {
            handle = CSystem::openFileHandle(path.c_str(), 2);
            std::vector<uint8_t> changed(file);
            if (fault == 1)
            {
                changed.resize(10);
            }
            else
            {
                changed[15] ^= 1;
            }
            ok = ok && handle != -1 && CSystem::writeFileHandle(handle, 0, changed.data(),
                static_cast<uint32_t>(changed.size()));
            ok = CSystem::closeFileHandle(&handle) && ok;
        }
        uint64_t unchangedHead = 987;
        std::vector<uint8_t> unchanged(1, 0xcc);
        ok = ok && !store.read(unchangedHead, unchanged) && unchangedHead == 987 &&
            unchanged == std::vector<uint8_t>(1, 0xcc);
        if (fault != 0)
        {
            ok = CSystem::deleteFile(CStringManager::Utf8ToUnicode(path)) && ok;
        }
        handle = CSystem::openFileHandle(path.c_str(), 2);
        ok = ok && handle != -1 && CSystem::writeFileHandle(handle, 0, file.data(), static_cast<uint32_t>(file.size()));
        ok = CSystem::closeFileHandle(&handle) && ok;
        uint64_t head = 0;
        std::vector<uint8_t> body;
        ok = ok && store.read(head, body) && head == published && body == original;
    }
    const bool closed = store.close();
    const bool cleaned = test.cleanup();
    return ok && closed && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::snapshotContention()
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    NetSenderGatewaySnapshot store;
    bool ok = store.open(test.m_directory) && NetClientAtomicAccess::open<CSystem>(test.m_path, 32, test.m_state, 0);
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "coordinator.bin"));
    for (uint32_t actor = 0; actor < 3 && ok; ++actor)
    {
        const std::string log = CSystem::joinPath(test.m_directory, CStringManager::Format("snapshot-child-%u.log", actor));
        test.m_logs.push_back(log);
        std::unique_ptr<NetTestProcess> process(new NetTestProcess);
        test.m_children.push_back(std::move(process));
        ok = test.m_children.back()->start(CSystem::currentExecutablePathUtf8(),
            {"--snapshot-child", test.m_directory, CStringManager::Format("%u", actor)}, log);
    }
    for (uint32_t actor = 0; actor < 3 && ok; ++actor)
    {
        ok = waitValue(test.m_state, 2 + actor, 1);
    }
    uint64_t expected = 0;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(test.m_state, 1, expected, 1, 0) == 1;
    const bool exited = test.finished();
    uint64_t head = 0;
    std::vector<uint8_t> bytes;
    ok = ok && exited && store.read(head, bytes) && bytes.size() == 4 &&
        bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 1 && bytes[3] == 44;
    const bool closed = store.close();
    // 仅枚举本轮新建独占目录；包含发生竞争且Windows读者暂时阻止删除的旧快照。
    const std::vector<std::string> files = CSystem::findFilePath(test.m_directory, 3);
    for (const std::string& file : files)
    {
        test.m_logs.push_back(file);
    }
    const bool cleaned = test.cleanup();
    return ok && closed && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::snapshotChild(const std::string& directory, uint32_t actor)
{
    if (actor > 2)
    {
        return 2;
    }
    NetSenderGatewaySnapshot store;
    std::vector<uint64_t> barrier;
    const std::string gate = CSystem::joinPath(directory, "control.bin");
    bool ok = store.open(directory) && NetClientAtomicAccess::open<CSystem>(gate, 32, barrier, 0);
    uint64_t expected = 0;
    ok = ok && NetClientAtomicAccess::exchange<CSystem>(barrier, 2 + actor, expected, 1, 0) == 1 &&
        waitValue(barrier, 1, 1);
    const uint64_t started = CSystem::monotonicMilliseconds();
    for (uint32_t completed = 0; completed < 100 && ok;)
    {
        uint64_t head = 0;
        std::vector<uint8_t> bytes;
        ok = store.read(head, bytes) && (bytes.empty() || bytes.size() == 4);
        if (!ok || CSystem::monotonicMilliseconds() - started >= 10000)
        {
            ok = false;
            break;
        }
        uint32_t count = 0;
        for (uint8_t byte : bytes)
        {
            count = (count << 8) | byte;
        }
        ++count;
        bytes.resize(4);
        for (uint32_t i = 0; i < 4; ++i)
        {
            bytes[i] = static_cast<uint8_t>(count >> ((3 - i) * 8));
        }
        uint64_t published = 0;
        const int32_t result = store.publish(head, bytes, published);
        if (result < 0)
        {
            ok = false;
        }
        else if (result == 1)
        {
            ++completed;
        }
    }
    const bool closed = store.close() && NetClientAtomicAccess::close<CSystem>(barrier, 0);
    return ok && closed ? 0 : 1;
}