#include "NetSubmissionWorkFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
// 全部依赖头已在夹具中包含。仅重命名本测试副本和时钟；循环体仍直接编译生产源码。
// for 后的恒真条件记录每次进入循环体，不修改分支、break、continue或返回值。
#define NetSenderSubmissionWait NetWorkProbeWait
#define NetSenderSubmission NetWorkProbeSubmission
#define NetSenderSubmissionState NetWorkProbeState
#define NetSenderSubmissionFront NetWorkProbeFront
#define NetSenderSubmissionPayload NetWorkProbePayload
#define NetSenderSubmissionInput NetWorkProbeInput
#define NetSenderSubmissionReceipt NetWorkProbeReceipt
#define NetSenderSubmissionEntry NetWorkProbeEntry
#define NetSenderSubmissionItem NetWorkProbeItem
#define NetSenderSubmissionAccess NetWorkProbeAccess
#define NetInterface NetSubmissionWorkClock
#define for(...) for (__VA_ARGS__) if (NetSubmissionWorkTest::step())
#include "../../NetInterface/NetInterface/src/NetSenderSubmissionState.cpp"
#include "../../NetInterface/NetInterface/src/NetSenderSubmission.cpp"
#undef for
#undef NetInterface
#undef NetSenderSubmissionAccess
#undef NetSenderSubmissionItem
#undef NetSenderSubmissionEntry
#undef NetSenderSubmissionReceipt
#undef NetSenderSubmissionInput
#undef NetSenderSubmissionPayload
#undef NetSenderSubmissionFront
#undef NetSenderSubmissionState
#undef NetSenderSubmission
#undef NetSenderSubmissionWait

// 计数仅由当前隔离用例线程访问，不向生产对象增加字段或测试入口
static uint64_t s_submissionSteps = 0;
uint64_t NetSubmissionWorkClock::m_now = 1000;

uint64_t NetSubmissionWorkClock::monotonicMilliseconds()
{
    return m_now;
}

bool NetSubmissionWorkTest::step()
{
    ++s_submissionSteps;
    return true;
}

/** 检查真实提交操作和独立预期，失败由正式runner报告
@param [in] value 待核验条件
@param [in] message 固定诊断，仅调用期间借用
*/
static void SubmissionWorkCheck(bool value, const char* message)
{
    if (!value)
    {
        throw std::runtime_error(message);
    }
}

/** 创建已发送但未回复的请求，保留完整在途身份
@param [in,out] queue 本用例独立提交对象
@param [in] count 请求数量
@param [out] ids 接收各次begin返回的非零标识
*/
static void SubmissionWorkOutstanding(NetWorkProbeSubmission& queue, uint32_t count, std::vector<uint64_t>& ids)
{
    const uint8_t body[3] = {7, 19, 31};
    for (uint32_t index = 0; index < count; ++index)
    {
        uint64_t id = 0;
        SubmissionWorkCheck(queue.begin(101, index + 1, 10000, id) == NI_OK &&
            queue.send(id, body, sizeof(body)) == NI_OK, "work outstanding admission");
        ids.push_back(id);
    }
    SubmissionWorkCheck(queue.beginPoll() == NI_OK, "work outstanding begin poll");
    NetSenderSubmissionCommand command = {};
    for (uint32_t index = 0; index < count; ++index)
    {
        SubmissionWorkCheck(queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_BEGIN &&
            command.m_id == ids[index], "work outstanding BEGIN");
        queue.finish(NI_OK);
        SubmissionWorkCheck(queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_SEND &&
            command.m_id == ids[index] && command.m_size == sizeof(body) &&
            std::memcmp(command.m_bytes, body, sizeof(body)) == 0, "work outstanding SEND");
        queue.finish(NI_OK);
    }
}

/** 在N个稳定在途请求后追加N条DATA或N个RPC，计数只覆盖追加后的owner推进
@param [in] count N，取64/128/256
@param [in] requests true追加RPC，false追加DATA
@return 操作和正文均正确且循环次数符合线性上界时true
*/
static bool SubmissionWorkBound(uint32_t count, bool requests)
{
    NetSubmissionWorkClock::m_now = 1000;
    NetWorkProbeSubmission queue;
    SubmissionWorkCheck(queue.start(1, 101) == NI_OK && queue.ready(1, 2 * count + 4, 4096) == NI_OK,
        "work start");
    std::vector<uint64_t> ids;
    SubmissionWorkOutstanding(queue, count, ids);
    const uint8_t bytes[3] = {11, 23, 47};
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_DATA;
    frame.m_productId = 101;
    frame.m_payload = bytes;
    frame.m_payloadSize = sizeof(bytes);
    for (uint32_t index = 0; index < count; ++index)
    {
        if (requests)
        {
            uint64_t id = 0;
            SubmissionWorkCheck(queue.begin(101, 1000 + index, 10000, id) == NI_OK &&
                queue.send(id, bytes, sizeof(bytes)) == NI_OK, "work added RPC");
            ids.push_back(id);
        }
        else
        {
            frame.m_requestId = 1000 + index;
            SubmissionWorkCheck(queue.data(frame) == NI_OK, "work added DATA");
        }
    }
    s_submissionSteps = 0;
    SubmissionWorkCheck(queue.beginPoll() == NI_OK, "work begin poll");
    NetSenderSubmissionCommand command = {};
    for (uint32_t index = 0; index < count; ++index)
    {
        if (requests)
        {
            SubmissionWorkCheck(queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_BEGIN &&
                command.m_id == ids[count + index], "work added BEGIN order");
            queue.finish(NI_OK);
        }
        SubmissionWorkCheck(queue.next(command) == NI_READY &&
            command.m_kind == (requests ? NET_SUBMIT_SEND : NET_SUBMIT_DATA), "work payload action");
        SubmissionWorkCheck(requests ? command.m_size == sizeof(bytes) &&
            std::memcmp(command.m_bytes, bytes, sizeof(bytes)) == 0 :
            command.m_frame.m_requestId == 1000 + index && command.m_frame.m_payloadSize == sizeof(bytes) &&
            std::memcmp(command.m_frame.m_payload, bytes, sizeof(bytes)) == 0, "work complete payload");
        queue.finish(NI_OK);
    }
    SubmissionWorkCheck(queue.next(command) == NI_NEED_MORE, "work unexpected extra action");
    const uint64_t steps = s_submissionSteps;
    // 队列按批导入、逐项接纳及一轮初始维护允许16*(N+K)+128次；
    // N=K且N递增时保持线性，禁止每条动作重复遍历N个稳定在途请求。
    const uint64_t limit = 32ULL * count + 128;
    for (size_t index = 0; index < ids.size(); ++index)
    {
        SubmissionWorkCheck(queue.complete(1, ids[index], command), "work complete original identity");
    }
    SubmissionWorkCheck(queue.idle() && queue.queuedBytes() == 0, "work retained ownership");
    std::printf("SUBMISSION_WORK n=%u rpc=%u loops=%llu limit=%llu pass=%u\n", count,
        requests ? 1U : 0U, static_cast<unsigned long long>(steps),
        static_cast<unsigned long long>(limit), steps <= limit ? 1U : 0U);
    return steps <= limit;
}

/** 验证缓存不得延迟同轮取消、导入到期、控制屏障和同步交付终态
*/
static void SubmissionWorkBoundaries()
{
    NetSubmissionWorkClock::m_now = 1000;
    NetSenderSubmissionOptions options;
    options.m_deliveryTimeoutMs = 5;
    NetWorkProbeSubmission queue(NetSenderSubmissionPools(), options);
    SubmissionWorkCheck(queue.start(1, 101) == NI_OK && queue.ready(1, 32, 4096) == NI_OK,
        "work boundaries start");
    std::vector<uint64_t> ids;
    SubmissionWorkOutstanding(queue, 3, ids);
    const uint8_t body = 73;
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_DATA;
    frame.m_productId = 101;
    frame.m_requestId = 7001;
    frame.m_payload = &body;
    frame.m_payloadSize = 1;
    NetSenderSubmissionCommand command = {}, result = {};
    SubmissionWorkCheck(queue.data(frame) == NI_OK && queue.beginPoll() == NI_OK &&
        queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_DATA, "work borrowed DATA");
    // 等价于运输发送回调中的公开cancel；先持有当前DATA，再发布另一个在途请求的取消。
    SubmissionWorkCheck(queue.cancel(ids[0]) == NI_OK && command.m_frame.m_payload[0] == body,
        "work cancellation during borrowed send");
    queue.finish(NI_OK);
    SubmissionWorkCheck(queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_CANCEL &&
        command.m_id == ids[0] && command.m_status == NI_RPC_CANCELLED, "work same-round cancellation");
    SubmissionWorkCheck(queue.complete(1, ids[0], result), "work cancel terminal identity");
    queue.finish(NI_OK);
    uint64_t expired = 0;
    SubmissionWorkCheck(queue.begin(101, 77, 5, expired) == NI_OK, "work reserve prior to import");
    NetSubmissionWorkClock::m_now = 1005;
    SubmissionWorkCheck(queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_TERMINAL &&
        command.m_id == expired && command.m_status == NI_RPC_TIMEOUT, "work same-round expired import");
    SubmissionWorkCheck(queue.complete(1, expired, result), "work expired terminal identity");
    queue.finish(NI_OK);
    uint64_t local = 0;
    SubmissionWorkCheck(queue.begin(101, 78, 5, local) == NI_OK && queue.beginPoll() == NI_OK &&
        queue.cancel(ids[1]) == NI_OK, "work dataOnly preparation");
    NetSubmissionWorkClock::m_now = 1010;
    SubmissionWorkCheck(queue.next(command, true) == NI_READY && command.m_kind == NET_SUBMIT_TERMINAL &&
        command.m_id == local && command.m_status == NI_RPC_TIMEOUT, "work blocked control hid local timeout");
    SubmissionWorkCheck(queue.complete(1, local, result), "work local terminal identity");
    queue.finish(NI_OK);
    SubmissionWorkCheck(queue.next(command, true) == NI_NEED_MORE &&
        queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_CANCEL && command.m_id == ids[1],
        "work dataOnly sent cancellation");
    SubmissionWorkCheck(queue.complete(1, ids[1], result), "work dataOnly cancellation identity");
    queue.finish(NI_OK);
    uint64_t ticket = 0;
    SubmissionWorkCheck(queue.dataSynchronous(frame, ticket) == NI_OK && queue.beginPoll() == NI_OK,
        "work receipt admission");
    NetSubmissionWorkClock::m_now = 1015;
    SubmissionWorkCheck(queue.next(command) == NI_NEED_MORE &&
        queue.synchronousResult(ticket, false) == NI_TIMEOUT &&
        queue.synchronousResult(ticket, true) == NI_TIMEOUT, "work receipt deadline and consume");
    SubmissionWorkCheck(queue.data(frame) == NI_OK && queue.next(command) == NI_READY &&
        command.m_kind == NET_SUBMIT_DATA && command.m_frame.m_payload[0] == body,
        "work consumed receipt blocked suffix");
    queue.finish(NI_OK);
    // 先让缓存看到两个取消，再在仍借用首项时由响应路径完成第二项，不能留下悬空就绪节点。
    uint64_t another = 0;
    SubmissionWorkCheck(queue.begin(101, 79, 10000, another) == NI_OK &&
        queue.send(another, &body, 1) == NI_OK && queue.beginPoll() == NI_OK, "work second cancellation setup");
    SubmissionWorkCheck(queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_BEGIN,
        "work second BEGIN");
    queue.finish(NI_OK);
    SubmissionWorkCheck(queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_SEND,
        "work second SEND");
    queue.finish(NI_OK);
    SubmissionWorkCheck(queue.cancel(ids[2]) == NI_OK && queue.cancel(another) == NI_OK &&
        queue.next(command) == NI_READY && command.m_kind == NET_SUBMIT_CANCEL, "work queued cancellations");
    const uint64_t taken = command.m_id;
    const uint64_t other = taken == ids[2] ? another : ids[2];
    SubmissionWorkCheck(queue.complete(1, other, result) && queue.complete(1, taken, result),
        "work retire cached cancellation");
    queue.finish(NI_OK);
    SubmissionWorkCheck(queue.next(command) == NI_NEED_MORE && queue.idle() && queue.queuedBytes() == 0,
        "work stale terminal candidate or leaked payload");
    std::printf("SUBMISSION_WORK_BOUNDARIES pass=1\n");
}

void NetSubmissionWorkTest::run()
{
    SubmissionWorkBoundaries();
    bool passed = true;
    for (uint32_t count = 64; count <= 256; count *= 2)
    {
        passed = SubmissionWorkBound(count, false) && passed;
        passed = SubmissionWorkBound(count, true) && passed;
    }
    SubmissionWorkCheck(passed, "submission repeated full request scan");
}
#else
void NetSubmissionWorkTest::run()
{
}
bool NetSubmissionWorkTest::step()
{
    return true;
}
#endif