#include "NetClientControlAtomicTest.h"
#include "../../NetSender/NetSender/src/NetSenderGatewayRegistry.h"
#include "CStringManager/CStringManagerAPI.h"

int NetClientControlAtomicTest::registrySemantics()
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    NetSenderGatewayRegistry registry;
    bool ok = registry.open(test.m_directory);
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "coordinator.bin"));
    NetSenderGatewayRegistryState state;
    NetSenderGatewayProcess a, b;
    a.m_pid = 123;
    a.m_birth = UINT64_C(0x100000001);
    b.m_pid = 456;
    b.m_birth = UINT64_C(0x200000001);
    uint64_t head = 0, ticketA = 0, ticketB = 0;
    ok = ok && registry.read(head, state) && head == 0 && state.m_epoch == 1 &&
        NetSenderGatewayRegistry::bind(state, a, "A1", false, 1, state.m_serial, ticketA) == 1 &&
        NetSenderGatewayRegistry::bind(state, b, "B1", false, 1, state.m_serial, ticketB) == 1 &&
        ticketA != ticketB && registry.publish(head, state, head) == 1;
    NetSenderGatewayRegistryState actual;
    uint64_t readHead = 0;
    ok = ok && registry.read(readHead, actual) && readHead == head && actual.m_bindings.size() == 2;
    // A stop时B仍有绑定；其后的B detach不产生延迟停止。
    ok = ok && NetSenderGatewayRegistry::release(state, a, ticketA, true) == 1 &&
        state.m_phase == NET_SENDER_GATEWAY_IDLE && registry.publish(head, state, head) == 1 &&
        NetSenderGatewayRegistry::release(state, b, ticketB, false) == 1 &&
        state.m_phase == NET_SENDER_GATEWAY_IDLE && registry.publish(head, state, head) == 1 &&
        NetSenderGatewayRegistry::release(state, a, ticketA, true) == 0 &&
        state.m_phase == NET_SENDER_GATEWAY_IDLE;
    uint64_t retained = 999;
    ok = ok && NetSenderGatewayRegistry::bind(state, a, "auto", true, 1, state.m_serial, retained) == -1 && retained == 999 &&
        NetSenderGatewayRegistry::bind(state, a, "A1", false, 1, state.m_serial, retained) == -1 && retained == 999 &&
        NetSenderGatewayRegistry::bind(state, a, "A2", false, 1, state.m_serial, retained) == 1 && retained != ticketA &&
        NetSenderGatewayRegistry::release(state, a, ticketA, true) == 0 &&
        state.m_bindings[0].m_bound;
    // 首次请求已完成后又解绑/重绑，旧请求及另一模块原请求都不能恢复绑定。
    const uint64_t lateRevision = state.m_serial;
    ticketA = retained;
    ok = ok && NetSenderGatewayRegistry::release(state, a, ticketA, false) == 1 &&
        NetSenderGatewayRegistry::bind(state, a, "A3-late-test", false, 1, state.m_serial, retained) == 1 &&
        NetSenderGatewayRegistry::release(state, a, retained, false) == 1;
    retained = 999;
    ok = ok && NetSenderGatewayRegistry::bind(state, a, "A2", false, 1, lateRevision, retained) == -1 &&
        retained == 999 &&
        NetSenderGatewayRegistry::bind(state, a, "A-other-module", false, 1, lateRevision, retained) == -1 &&
        retained == 999 &&
        NetSenderGatewayRegistry::bind(state, a, "A4-new", false, 1, state.m_serial, retained) == 1;
    ticketA = retained;
    NetSenderGatewayProcess owner;
    owner.m_pid = 789;
    owner.m_birth = UINT64_C(0x300000001);
    ok = ok && NetSenderGatewayRegistry::claim(state, owner, false, 1) == 1 && NetSenderGatewayRegistry::bind(state, b, "B2", false, 1, state.m_serial, ticketB) == 1 &&
        NetSenderGatewayRegistry::release(state, a, ticketA, false) == 1 &&
        NetSenderGatewayRegistry::release(state, b, ticketB, true) == 1 &&
        state.m_phase == NET_SENDER_GATEWAY_STOPPING && state.m_epoch == 2 &&
        registry.publish(head, state, head) == 1;
    // 关闭中拒绝新登记；新的明确启动只能在上一代清理完成后重新尝试。
    retained = 999;
    ok = ok && NetSenderGatewayRegistry::bind(state, a, "A3", false, 2, state.m_serial, retained) == -1 && retained == 999;
    ok = ok && NetSenderGatewayRegistry::finished(state, owner) == 1 &&
        state.m_phase == NET_SENDER_GATEWAY_IDLE && NetSenderGatewayRegistry::bind(state, a, "A3", false, 1, state.m_serial, retained) == -1 &&
        NetSenderGatewayRegistry::bind(state, a, "A3", false, 2, state.m_serial, retained) == 1;
    // 覆盖交接已进入STOPPING仍保留业务资格，此时destroy必须撤销覆盖请求而非仅看phase幂等。
    NetSenderGatewayProcess manager, replacement;
    manager.m_pid = 1001;
    manager.m_birth = UINT64_C(0x400000001);
    replacement.m_pid = 1002;
    replacement.m_birth = UINT64_C(0x500000001);
    ok = ok && NetSenderGatewayRegistry::claim(state, owner, false, 2) == 1 &&
        NetSenderGatewayRegistry::grant(state, owner, manager, state.m_launch) == 1 &&
        NetSenderGatewayRegistry::started(state, manager, state.m_launch) == 1 &&
        NetSenderGatewayRegistry::claim(state, replacement, true, 2) == 1 &&
        NetSenderGatewayRegistry::destroy(state) == 1 && state.m_epoch == 3 &&
        state.m_phase == NET_SENDER_GATEWAY_STOPPING && !state.m_bindings[0].m_bound &&
        NetSenderGatewayRegistry::finished(state, owner) == 1;
    // 手工命令已取得IDLE的epoch但子进程还未claim；再次destroy必须确实撤销旧请求。
    const uint64_t queued = state.m_epoch;
    ok = ok && NetSenderGatewayRegistry::destroy(state) == 1 && state.m_epoch > queued &&
        state.m_phase == NET_SENDER_GATEWAY_IDLE && NetSenderGatewayRegistry::claim(state, replacement, false, queued) < 0 &&
        registry.publish(head, state, head) == 1 && registry.read(readHead, actual) &&
        readHead == head && actual.m_epoch == state.m_epoch && !actual.m_bindings[0].m_bound;
    const bool closed = registry.close();
    const std::vector<std::string> files = CSystem::findFilePath(test.m_directory, 3);
    test.m_logs.insert(test.m_logs.end(), files.begin(), files.end());
    const bool cleaned = test.cleanup();
    return ok && closed && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::registryFormat()
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    NetSenderGatewayRegistry registry;
    NetSenderGatewaySnapshot raw;
    bool ok = registry.open(test.m_directory) && raw.open(test.m_directory);
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "coordinator.bin"));
    NetSenderGatewayRegistryState state;
    NetSenderGatewayProcess a;
    a.m_pid = 123;
    a.m_birth = UINT64_C(0x0102030405060708);
    uint64_t ticket = 0, head = 0;
    ok = ok && NetSenderGatewayRegistry::bind(state, a, "A", false, 1, state.m_serial, ticket) == 1 &&
        registry.publish(0, state, head) == 1;
    std::vector<uint8_t> bytes;
    ok = ok && raw.read(head, bytes) && bytes.size() == 209;
    // 格式是20个固定64位字段，随后6个64位字段及请求字节。
    for (uint32_t fault = 0; fault < 7 && ok; ++fault)
    {
        std::vector<uint8_t> invalid(bytes);
        if (fault == 0)
        {
            invalid[79] = 2; // m_granted只允许0/1。
        }
        else if (fault == 1)
        {
            invalid[143] = 2; // 登记数改2，再追加同PID记录。
            invalid.insert(invalid.end(), bytes.begin() + 160, bytes.end());
        }
        else if (fault == 2)
        {
            invalid.pop_back();
        }
        else if (fault == 3)
        {
            invalid.push_back(0xff);
        }
        else if (fault == 4)
        {
            invalid[151] = 1; // 非空命令PID缺少完整创建身份。
        }
        else if (fault == 5)
        {
            invalid[159] = 1; // 空命令PID却有创建身份。
        }
        else
        {
            invalid[151] = 1;
            invalid[159] = 1; // IDLE阶段不得保留启动确认责任。
        }
        ok = raw.publish(head, invalid, head) == 1 && ok;
        NetSenderGatewayRegistryState unchanged;
        unchanged.m_epoch = 987;
        uint64_t unchangedHead = 999;
        ok = ok && !registry.read(unchangedHead, unchanged) && unchangedHead == 999 &&
            unchanged.m_epoch == 987 && unchanged.m_bindings.empty();
    }
    const bool closed = raw.close() && registry.close();
    const std::vector<std::string> files = CSystem::findFilePath(test.m_directory, 3);
    test.m_logs.insert(test.m_logs.end(), files.begin(), files.end());
    const bool cleaned = test.cleanup();
    return ok && closed && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::registryStartup()
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    NetSenderGatewayRegistry first;
    NetSenderGatewayRegistry second;
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "coordinator.bin"));
    bool ok = first.open(test.m_directory) && second.open(test.m_directory);
    NetSenderGatewayRegistryState left, right;
    uint64_t head = 0, rightHead = 0;
    NetSenderGatewayProcess a, b, manager;
    a.m_pid = 123; a.m_birth = UINT64_C(0x100000001);
    b.m_pid = 456; b.m_birth = UINT64_C(0x200000001);
    manager.m_pid = 789; manager.m_birth = UINT64_C(0x300000001);
    ok = ok && first.read(head, left) && second.read(rightHead, right) &&
        NetSenderGatewayRegistry::claim(left, a, false, 1) == 1 &&
        NetSenderGatewayRegistry::claim(right, b, false, 1) == 1 &&
        first.publish(head, left, head) == 1 && second.publish(rightHead, right, rightHead) == 0 &&
        second.read(rightHead, right) && NetSenderGatewayRegistry::claim(right, b, false, 1) == 0 &&
        NetSenderGatewayRegistry::claim(right, b, true, 1) == 0;
    const uint64_t launch = left.m_launch;
    ok = ok && launch != 0 && left.m_pendingLaunch && !left.m_granted && !left.m_started &&
        NetSenderGatewayRegistry::grant(left, b, manager, launch) == -1 &&
        NetSenderGatewayRegistry::grant(left, a, manager, launch + 1) == -1 &&
        NetSenderGatewayRegistry::grant(left, a, manager, launch) == 1 &&
        NetSenderGatewayRegistry::grant(left, a, manager, launch) == 0 &&
        first.publish(head, left, head) == 1 &&
        NetSenderGatewayRegistry::started(left, manager, launch) == 1 && left.m_started &&
        !left.m_ready && !left.m_pendingLaunch && left.m_phase == NET_SENDER_GATEWAY_RUNNING &&
        first.publish(head, left, head) == 1;
    // 覆盖取得资格只发起原代停止；原Manager实际结束前不许可创建新Manager。
    ok = ok && NetSenderGatewayRegistry::claim(left, b, true, 1) == 1 &&
        left.m_phase == NET_SENDER_GATEWAY_STOPPING && left.m_guard.equals(a) && left.m_replacer.equals(b) &&
        first.publish(head, left, head) == 1 &&
        NetSenderGatewayRegistry::claim(left, b, true, 1) == 0 &&
        NetSenderGatewayRegistry::finished(left, a) == 1 && left.m_phase == NET_SENDER_GATEWAY_IDLE &&
        left.m_replacer.equals(b) && first.publish(head, left, head) == 1 &&
        NetSenderGatewayRegistry::claim(left, a, false, 1) == 0 &&
        NetSenderGatewayRegistry::claim(left, b, true, 1) == 1 &&
        left.m_guard.equals(b) && left.m_replacer.m_pid == 0 && left.m_launch > launch &&
        first.publish(head, left, head) == 1;
    // 覆盖候选放弃时只撤回自己的预留；旧Guard和Manager仍需按原停止流程退出。
    NetSenderGatewayRegistryState withdrawing;
    ok = NetSenderGatewayRegistry::claim(withdrawing, a, false, 1) == 1 && ok;
    ok = NetSenderGatewayRegistry::grant(withdrawing, a, manager, withdrawing.m_launch) == 1 && ok;
    ok = NetSenderGatewayRegistry::started(withdrawing, manager, withdrawing.m_launch) == 1 && ok;
    ok = NetSenderGatewayRegistry::claim(withdrawing, b, true, 1) == 1 && ok;
    const uint64_t previousLaunch = withdrawing.m_launch;
    ok = NetSenderGatewayRegistry::finished(withdrawing, manager) == 0 &&
        withdrawing.m_replacer.equals(b) && ok;
    ok = NetSenderGatewayRegistry::finished(withdrawing, b) == 1 &&
        withdrawing.m_replacer.m_pid == 0 && withdrawing.m_guard.equals(a) &&
        withdrawing.m_manager.equals(manager) && withdrawing.m_phase == NET_SENDER_GATEWAY_STOPPING &&
        withdrawing.m_launch == previousLaunch && !withdrawing.m_revoked && ok;
    ok = NetSenderGatewayRegistry::finished(withdrawing, b) == 0 &&
        NetSenderGatewayRegistry::finished(withdrawing, a) == 1 &&
        withdrawing.m_phase == NET_SENDER_GATEWAY_IDLE &&
        NetSenderGatewayRegistry::claim(withdrawing, a, false, 1) == 1 && ok;
    // destroy卡在已发布PendingLaunch、尚未登记Manager的窗口；旧许可和STARTED均不能提交。
    const uint64_t pending = left.m_launch;
    ok = ok && NetSenderGatewayRegistry::destroy(left) == 1 && left.m_pendingLaunch &&
        left.m_phase == NET_SENDER_GATEWAY_STOPPING && left.m_epoch == 2 &&
        NetSenderGatewayRegistry::grant(left, b, manager, pending) == -1 &&
        NetSenderGatewayRegistry::started(left, manager, pending) == -1 &&
        NetSenderGatewayRegistry::claim(left, a, true, 1) == -1 &&
        first.publish(head, left, head) == 1 &&
        NetSenderGatewayRegistry::finished(left, b) == 1 && !left.m_pendingLaunch &&
        left.m_phase == NET_SENDER_GATEWAY_IDLE && first.publish(head, left, head) == 1;
    uint64_t unchanged = 999;
    NetSenderGatewayRegistryState invalid;
    invalid.m_phase = NET_SENDER_GATEWAY_STARTING;
    invalid.m_guard = a;
    ok = ok && first.publish(head, invalid, unchanged) == -1 && unchanged == 999;
    invalid = NetSenderGatewayRegistryState();
    invalid.m_revoked = true;
    uint64_t ignoredTicket = 0;
    ok = ok && NetSenderGatewayRegistry::bind(invalid, a, "A", false, 1, invalid.m_serial, ignoredTicket) == 1;
    invalid.m_revoked = true;
    ok = ok && first.publish(head, invalid, unchanged) == -1 && unchanged == 999;
    const bool closed = first.close() && second.close();
    const std::vector<std::string> files = CSystem::findFilePath(test.m_directory, 3);
    test.m_logs.insert(test.m_logs.end(), files.begin(), files.end());
    const bool cleaned = test.cleanup();
    return ok && closed && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::registryStartupAcknowledgement()
{
    NetClientControlAtomicTest test;
    if (!test.prepare()) { return 1; }
    NetSenderGatewayRegistry registry;
    bool ok = registry.open(test.m_directory);
    test.m_logs.push_back(CSystem::joinPath(test.m_directory, "coordinator.bin"));
    NetSenderGatewayProcess guard, manager, next, command, stranger;
    guard.m_pid = 123; guard.m_birth = UINT64_C(0x100000001);
    manager.m_pid = 456; manager.m_birth = UINT64_C(0x200000001);
    next.m_pid = 789; next.m_birth = UINT64_C(0x300000001);
    command.m_pid = 1001; command.m_birth = UINT64_C(0x1122334455667788);
    stranger = command; stranger.m_birth ^= UINT64_C(0x100000000);
    NetSenderGatewayRegistryState state;
    uint64_t head = 0;
    ok = ok && NetSenderGatewayRegistry::claim(state, guard, false, 1, command) == 1 &&
        state.m_command.equals(command) &&
        NetSenderGatewayRegistry::acknowledge(state, command, 1, state.m_launch) == -1 &&
        NetSenderGatewayRegistry::grant(state, guard, manager, state.m_launch) == 1 &&
        NetSenderGatewayRegistry::started(state, manager, state.m_launch) == 1;
    const uint64_t firstLaunch = state.m_launch;
    ok = ok && registry.publish(head, state, head) == 1;
    NetSenderGatewayRegistryState actual;
    uint64_t observed = 0;
    ok = ok && registry.read(observed, actual) && observed == head &&
        actual.m_command.equals(command) && actual.m_manager.equals(manager) &&
        NetSenderGatewayRegistry::claim(actual, next, true, 1) == 0 &&
        NetSenderGatewayRegistry::acknowledge(actual, stranger, 1, firstLaunch) == -1 &&
        NetSenderGatewayRegistry::acknowledge(actual, command, 2, firstLaunch) == -1 &&
        NetSenderGatewayRegistry::acknowledge(actual, command, 1, firstLaunch + 1) == -1 &&
        actual.m_command.equals(command) &&
        NetSenderGatewayRegistry::acknowledge(actual, command, 1, firstLaunch) == 1 &&
        actual.m_command.m_pid == 0 &&
        NetSenderGatewayRegistry::acknowledge(actual, command, 1, firstLaunch) == -1 &&
        NetSenderGatewayRegistry::claim(actual, next, true, 1) == 1;
    uint64_t waitingTicket = 0;
    ok = ok && NetSenderGatewayRegistry::bind(actual, command, "waiting-cover", false, 1,
        actual.m_serial, waitingTicket) == 1 && waitingTicket != 0 &&
        actual.m_phase == NET_SENDER_GATEWAY_STOPPING &&
        NetSenderGatewayRegistry::finished(actual, guard) == 1 &&
        NetSenderGatewayRegistry::claim(actual, next, true, 1, command) == 1 &&
        actual.m_command.equals(command) && actual.m_launch > firstLaunch &&
        NetSenderGatewayRegistry::acknowledge(actual, command, 1, firstLaunch) == -1;
    ok = ok && NetSenderGatewayRegistry::destroy(actual) == 1 &&
        NetSenderGatewayRegistry::acknowledge(actual, command, 1, actual.m_launch) == -1 &&
        NetSenderGatewayRegistry::finished(actual, next) == 1 && actual.m_command.m_pid == 0 &&
        registry.publish(head, actual, head) == 1 && registry.read(observed, actual) &&
        actual.m_phase == NET_SENDER_GATEWAY_IDLE && actual.m_command.m_pid == 0;
    const bool closed = registry.close();
    const std::vector<std::string> files = CSystem::findFilePath(test.m_directory, 3);
    test.m_logs.insert(test.m_logs.end(), files.begin(), files.end());
    return test.cleanup() && closed && ok ? 0 : 1;
}