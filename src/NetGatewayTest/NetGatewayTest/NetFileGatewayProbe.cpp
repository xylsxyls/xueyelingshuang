#include "NetSenderTestClient.h"
#include <stdexcept>
#include "NetFileGatewayProbe.h"
#include "../../NetServerManager/NetServerManager/NetServerEnrollment.h"
#include "NetInterfaceTestAccess.h"
#include "NetInterfaceNativeTestCases.h"
#ifdef _WIN32
#include "NetInterfaceTlsTestCases.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <chrono>
#include <ctime>
#include <sstream>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <windows.h>

/** 核对文件探针收尾回归的独立预期
@param [in] condition 必须成立的预期
@param [in] reason 失败诊断，借用至返回
*/
static void CheckFileCleanup(bool condition, const char* reason)
{
    if (!condition)
    {
        throw std::runtime_error(reason);
    }
}

NetFileGatewayProbe::NetFileGatewayProbe(bool server) :
m_finished(false),
m_finishing(false),
m_directoryOwned(false),
m_server(server),
m_ready(false),
m_bad(false),
m_closed(false),
m_closeCount(0),
m_generation(0),
m_receiving(false),
m_replyPending(false),
m_completed(0),
m_file(0),
m_openJob(0),
m_request(0),
m_finishAt(0),
m_sender(nullptr)
{
    std::memset(&m_control, 0, sizeof(m_control));
    std::memset(&m_info, 0, sizeof(m_info));
    std::memset(&m_outer, 0, sizeof(m_outer));
    std::memset(&m_origin, 0, sizeof(m_origin));
    m_expected.resize(2357);
    for (uint32_t index = 0; index < m_expected.size(); ++index)
    {
        m_expected[index] = static_cast<uint8_t>(index * 17);
    }
    std::string parent = CStringManager::AnsiToUtf8(CSystem::GetCurrentExePath());
    uint8_t random[8] = {};
    m_bad = NetInterface::entropyBytes(CSystem::secureRandomBytesCallback, nullptr, random, sizeof(random)) != NI_OK;
    std::ostringstream directory;
    directory << "FileGateway68_" << CSystem::currentProcessPid() << '_';
    for (uint32_t index = 0; index < 8; ++index)
    {
        directory << std::hex << static_cast<uint32_t>(random[index]);
    }
    m_directory = CSystem::joinPath(parent, directory.str());
    m_part = CSystem::joinPath(m_directory, "owned.part");
    m_final = CSystem::joinPath(m_directory, "owned.bin");
    m_source = m_server ? m_final : CSystem::joinPath(m_directory, "source.bin");
    m_cleanupPaths[0] = CStringManager::Utf8ToUnicode(m_directory);
    m_cleanupPaths[1] = CStringManager::Utf8ToUnicode(m_source);
    m_cleanupPaths[2] = CStringManager::Utf8ToUnicode(m_part);
    m_cleanupPaths[3] = CStringManager::Utf8ToUnicode(m_final);
    if (!m_bad)
    {
        // 已有目录不取得所有权，避免随机名碰撞时清理别人的文件。
        m_directoryOwned = CreateDirectoryW(m_cleanupPaths[0].c_str(), nullptr) != FALSE;
        m_bad = !m_directoryOwned;
    }
    if (!m_server)
    {
        NetNativeFileTestOwner fixture;
        m_bad = m_bad || !((fixture.m_handle = CSystem::openFileHandle(m_source.c_str(), 2)) != -1) ||
                !CSystem::writeFileHandle(fixture.m_handle, 0, m_expected.data(), static_cast<uint32_t>(m_expected.size())) || !CSystem::flushFileHandle(fixture.m_handle) || !CSystem::closeFileHandle(&fixture.m_handle);
    }
    m_bad = m_bad || m_io.init() != NI_OK;
}

NetFileGatewayProbe::~NetFileGatewayProbe()
{
    finish();
    if (!m_io.released() || m_flow || m_sender)
    {
        // finish已经报告超时失败。生命期owner必须保留流及完成队列，直到实际I/O交还所有权。
        // 此兜底可能等待系统I/O，不把有界观察失败伪装成有界销毁或测试通过。
        std::fprintf(stderr, "FILE_OWNER_WAIT_AFTER_FAILURE\n");
        for (;;)
        {
            const bool files = finishFiles();
            const bool gateway = finishGateway();
            if (files && gateway)
            {
                break;
            }
            CSystem::Sleep(1);
        }
    }
    const bool cleaned = cleanupFiles();
    m_bad = m_bad || !cleaned;
    m_finished = cleaned;
}

bool NetFileGatewayProbe::finish()
{
    if (m_finished)
    {
        return !m_bad;
    }
    if (!m_finishing)
    {
        m_finishing = true;
        if (m_flow && !m_flow->done())
        {
            m_flow->cancel();
        }
        m_io.stop();
        m_replyPending = false;
        NetInterface::wipe(m_reply.data(), static_cast<uint32_t>(m_reply.size()));
        m_reply.clear();
        if (m_service)
        {
            m_service->shutdown();
            m_service.reset();
        }
        if (m_sender)
        {
            m_sender->uninitGateway();
        }
    }
    const uint64_t kFinishWaitMs = 5000;
    const uint64_t deadline = now() + kFinishWaitMs;
    bool files = false;
    bool gateway = false;
    do
    {
        files = finishFiles();
        gateway = finishGateway();
        if (files && gateway)
        {
            break;
        }
        CSystem::Sleep(1);
    }
    while (now() < deadline);
    if (!files || !gateway || now() >= deadline)
    {
        std::fprintf(stderr, "FILE_CLEANUP_TIMEOUT backend=%u transfer=%u released=%u gateway=%u\n",
            m_io.done() ? 1U : 0U, !m_flow || m_flow->done() ? 1U : 0U,
            m_io.released() ? 1U : 0U, gateway ? 1U : 0U);
        m_bad = true;
        return false;
    }
    const bool cleaned = cleanupFiles();
    m_bad = m_bad || !cleaned;
    m_finished = cleaned;
    return m_finished && !m_bad;
}

bool NetFileGatewayProbe::finishFiles()
{
    if (!m_io.released())
    {
        pollFiles();
        const bool backendDone = m_io.done();
        const bool transferDone = !m_flow || m_flow->done();
        NetFileIoResult pending = {};
        const int32_t queued = m_io.peek(pending);
        if (queued != NI_READY && queued != NI_NEED_MORE)
        {
            m_bad = true;
        }
        if (!backendDone || !transferDone || queued != NI_NEED_MORE || m_openJob != 0)
        {
            return false;
        }
        // 后台done只说明句柄已释放；完成队列及流也已结算后，才可销毁两者。
        m_file = 0;
        m_flow.reset();
        m_io.uninit();
        if (!m_io.released())
        {
            m_bad = true;
            return false;
        }
        m_bad = m_bad || m_io.status() != NI_OK;
    }
    if (m_flow || m_openJob != 0)
    {
        m_bad = true;
        return false;
    }
    return true;
}

bool NetFileGatewayProbe::finishGateway()
{
    if (m_sender)
    {
        if (m_sender->pollGateway())
        {
            return false;
        }
        if (m_sender->releaseGateway() != NI_OK)
        {
            m_bad = true;
            return false;
        }
        m_sender = nullptr;
    }
    if (m_receiving)
    {
        ProcessWork::instance().uninitReceive();
        m_receiving = false;
    }
    return true;
}

bool NetFileGatewayProbe::cleanupFiles()
{
    if (!m_directoryOwned)
    {
        return true;
    }
    if (!m_io.released() || m_flow)
    {
        return false;
    }
    bool cleaned = true;
    for (size_t index = 1; index < 4; ++index)
    {
        uint32_t error = 0;
        const bool removed = CSystem::deleteFile(m_cleanupPaths[index], &error);
        if (!removed && error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
        {
            std::fprintf(stderr, "FILE_CLEANUP_DELETE_FAILED item=%u error=%u\n",
                static_cast<uint32_t>(index), error);
            cleaned = false;
        }
    }
    if (!RemoveDirectoryW(m_cleanupPaths[0].c_str()))
    {
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
        {
            std::fprintf(stderr, "FILE_CLEANUP_DIRECTORY_FAILED error=%u\n", static_cast<uint32_t>(error));
            return false;
        }
    }
    m_directoryOwned = false;
    return cleaned;
}

NetFileIoResult NetFileGatewayProbe::waitCleanupIo(NetFileIo& io)
{
    const uint64_t kIoWaitMs = 5000;
    const uint64_t deadline = now() + kIoWaitMs;
    NetFileIoResult result = {};
    for (;;)
    {
        const int32_t ready = io.peek(result);
        CheckFileCleanup(now() < deadline, "file cleanup regression actual I/O timeout");
        if (ready == NI_READY)
        {
            return result;
        }
        CheckFileCleanup(ready == NI_NEED_MORE, "file cleanup regression peek failed");
        CSystem::Sleep(1);
    }
}

uint64_t NetFileGatewayProbe::prepareCleanupRead()
{
    CheckFileCleanup(openFile(), "file cleanup regression open submission");
    const NetFileIoResult opened = waitCleanupIo(m_io);
    CheckFileCleanup(opened.id == m_openJob && opened.operation == NET_FILE_IO_OPEN_READ &&
        opened.result == NI_OK && opened.file != 0 && opened.length == m_expected.size(),
        "file cleanup regression actual source open");
    CheckFileCleanup(m_io.consume(opened.id) == NI_OK, "file cleanup regression consume source open");
    m_openJob = 0;
    m_file = opened.file;
    m_info.direction = 1;
    m_info.state = NI_FILE_TRANSFERRING;
    m_info.chunk = 1024;
    m_info.window = 2;
    m_info.total = m_expected.size();
    m_info.stream = UINT64_C(0x1234567887654321);
    m_info.expiresUtc = static_cast<uint64_t>(std::time(nullptr)) + 60;
    m_info.transfer[0] = 1;
    m_info.token[0] = 2;
    CheckFileCleanup(NetInterface::sha256(m_expected.data(), static_cast<uint32_t>(m_expected.size()),
        m_info.hash, sizeof(m_info.hash)) == NI_OK, "file cleanup regression source hash");
    m_flow.reset(new NetFileTransfer());
    CheckFileCleanup(m_flow->start(m_io, m_file, m_info, 4, true, nullptr, nullptr, now()) == NI_OK,
        "file cleanup regression actual transfer start");
    m_file = 0;
    CheckFileCleanup(m_flow->poll(now()) >= 0, "file cleanup regression actual READ submission");
    const NetFileIoResult read = waitCleanupIo(m_io);
    CheckFileCleanup(read.id != opened.id && read.operation == NET_FILE_IO_READ && read.file == opened.file &&
        read.result == NI_OK && read.offset == 0 && read.size == 1024 && read.bytes != nullptr &&
        std::memcmp(read.bytes, m_expected.data(), 1024) == 0,
        "file cleanup regression queued READ must contain actual source bytes");
    CheckFileCleanup(!m_flow->done(), "file cleanup regression READ remains undispatched");
    return read.id;
}

void NetFileGatewayProbe::cleanupRegression()
{
    for (uint32_t scenario = 0; scenario < 5; ++scenario)
    {
        // 0: READ完成未分派；1: 同一状态已有失败；2/3: 客户端/服务端OPEN未分派；4: 实际OPEN失败。
        NetFileGatewayProbe probe(scenario == 3);
        CheckFileCleanup(!probe.m_bad && probe.m_directoryOwned && probe.m_io.accepting(),
            "file cleanup regression actual backend and owned directory");
        if (scenario < 2)
        {
            const uint64_t readId = probe.prepareCleanupRead();
            if (scenario == 1)
            {
                probe.m_bad = true;
                probe.pollFiles();
                NetFileIoResult next = {};
                const int32_t queued = probe.m_io.peek(next);
                CheckFileCleanup(queued == NI_NEED_MORE || (queued == NI_READY && next.id != readId),
                    "file cleanup regression existing failure must still consume READ");
                CheckFileCleanup(probe.m_bad, "file cleanup regression preserves original failure");
            }
        }
        else if (scenario < 4)
        {
            CheckFileCleanup(probe.openFile(), "file cleanup regression unfinished OPEN submission");
            const NetFileIoResult opened = waitCleanupIo(probe.m_io);
            CheckFileCleanup(opened.id == probe.m_openJob && opened.result == NI_OK && opened.file != 0 &&
                opened.operation == (scenario == 3 ? NET_FILE_IO_OPEN_NEW : NET_FILE_IO_OPEN_READ),
                "file cleanup regression OPEN completed without business dispatch");
        }
        else
        {
            CheckFileCleanup(CSystem::deleteFile(probe.m_cleanupPaths[1]),
                "file cleanup regression remove owned source before OPEN");
            CheckFileCleanup(probe.openFile(), "file cleanup regression failing OPEN submission");
            const NetFileIoResult opened = waitCleanupIo(probe.m_io);
            CheckFileCleanup(opened.id == probe.m_openJob && opened.operation == NET_FILE_IO_OPEN_READ &&
                opened.result < 0 && opened.file == 0, "file cleanup regression actual failed OPEN result");
            probe.pollFiles();
            NetFileIoResult next = {};
            CheckFileCleanup(probe.m_bad && probe.m_io.peek(next) == NI_NEED_MORE,
                "file cleanup regression failed OPEN must still be consumed");
        }
        const bool expectedSuccess = scenario != 1 && scenario != 4;
        const bool finished = probe.finish();
        CheckFileCleanup(finished == expectedSuccess && probe.m_bad == !expectedSuccess,
            "file cleanup regression finish preserves success or original failure");
        CheckFileCleanup(probe.m_finished && probe.m_finishing && probe.m_io.done() && probe.m_io.released() &&
            !probe.m_flow && probe.m_file == 0 && probe.m_openJob == 0,
            "file cleanup regression worker, transfer and backend must all finish");
        CheckFileCleanup(probe.m_completed == 0 && probe.m_request == 0 && !probe.m_replyPending,
            "file cleanup regression must not start a later business operation");
        CheckFileCleanup(!probe.m_directoryOwned, "file cleanup regression releases owned directory");
        const DWORD attributes = GetFileAttributesW(probe.m_cleanupPaths[0].c_str());
        const DWORD error = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
        CheckFileCleanup(attributes == INVALID_FILE_ATTRIBUTES &&
            (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND),
            "file cleanup regression removes only its fixture directory");
        CheckFileCleanup(probe.finish() == expectedSuccess, "file cleanup regression repeated finish");
        // 晚到就绪/响应及主动OPEN入口均不能越过收尾状态，也不能清掉既有失败。
        probe.onSessionReady(1, 4, 1024);
        probe.onSessionResult(1, 1, 4, NI_FILE_OPEN_UPLOAD, NI_RPC_SUCCESS, nullptr, 0);
        probe.onServiceReady(1);
        NetInterfaceFrame frame = {};
        NetInterfaceOrigin origin = {};
        CheckFileCleanup(probe.onSessionFrame(1, frame) && probe.onServiceFrame(frame, origin) &&
            !probe.openFile() && !probe.sendOpen(), "file cleanup regression closing admission");
        probe.pollFiles();
        CheckFileCleanup(probe.finish() == expectedSuccess && probe.m_bad == !expectedSuccess &&
            probe.m_openJob == 0 && probe.m_request == 0 && !probe.m_flow && !probe.m_replyPending,
            "file cleanup regression late callbacks remain inert");
    }
    observerRegression();
    std::printf("FILE_CLEANUP_REGRESSION_PASS scenarios=5\n");
}

void NetFileGatewayProbe::observerRegression()
{
    uint32_t failures = 0;
    for (uint32_t scenario = 0; scenario < 13; ++scenario)
    {
        const bool server = (scenario >= 6 && scenario <= 8) || scenario == 10 || scenario == 12;
        NetFileGatewayProbe probe(server);
        CheckFileCleanup(!probe.m_bad, "file observer regression fixture initialization");
        // 独立构造回调前置条件，不冒充实际网络完成；真实文件场景仍由run执行。
        probe.m_ready = true;
        probe.m_generation = 7;
        probe.m_completed = scenario == 5 ? 1 : 2;
        if (scenario < 6)
        {
            probe.onSessionClosed(scenario == 2 ? 8 : 7, scenario == 3 ? NI_TIMEOUT : NI_OK,
                scenario == 4 ? 1 : 0);
            if (scenario == 1)
            {
                probe.onSessionClosed(7, NI_OK, 0);
            }
        }
        else if (scenario < 9)
        {
            probe.onServiceClosed(scenario == 8 ? NI_TIMEOUT : NI_OK);
            if (scenario == 7)
            {
                probe.onServiceClosed(NI_OK);
            }
        }
        else if (scenario == 9)
        {
            probe.onSessionReady(7, 4, 4096);
        }
        else if (scenario == 10)
        {
            probe.onServiceReady(7);
        }
        else
        {
            probe.m_ready = false;
            probe.m_generation = 0;
            if (server)
            {
                probe.onServiceReady(0);
            }
            else
            {
                probe.onSessionReady(0, 4, 4096);
            }
        }
        const bool expectedBad = scenario != 0 && scenario != 6;
        const uint32_t expectedCloses = scenario >= 9 ? 0 : ((scenario == 1 || scenario == 7) ? 2 : 1);
        bool passed = probe.m_bad == expectedBad && probe.m_closeCount == expectedCloses &&
            probe.m_closed == (expectedCloses != 0) && (scenario >= 11 || probe.m_generation == 7);
        const bool finished = probe.finish();
        passed = passed && finished == !expectedBad && probe.m_finished && !probe.m_directoryOwned;
        std::printf("FILE_OBSERVER scenario=%u %s\n", scenario, passed ? "PASS" : "FAIL");
        if (!passed)
        {
            ++failures;
        }
    }
    CheckFileCleanup(failures == 0, "file observer duplicate, generation and close reason contract");
}

uint64_t NetFileGatewayProbe::now()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool NetFileGatewayProbe::openFile()
{
    if (m_finishing || m_bad || m_openJob != 0)
    {
        return false;
    }
    NetFileIoRequest request = {};
    if (m_io.nextRequestId(request.id) != NI_OK)
    {
        return false;
    }
    const bool sender = m_server ? m_completed == 1 : m_completed == 0;
    request.operation = sender ? NET_FILE_IO_OPEN_READ : NET_FILE_IO_OPEN_NEW;
    request.path = sender ? m_source.c_str() : m_part.c_str();
    if (m_io.submit(request) != NI_OK)
    {
        return false;
    }
    m_openJob = request.id;
    return true;
}

bool NetFileGatewayProbe::sendOpen()
{
    if (m_finishing || m_bad || !m_sender)
    {
        return false;
    }
    std::memset(&m_control, 0, sizeof(m_control));
    m_control.operation = m_completed == 0 ? NI_FILE_OPEN_UPLOAD : NI_FILE_OPEN_DOWNLOAD;
    m_control.chunk = 1024;
    m_control.window = 2;
    if (NetInterface::entropyBytes(CSystem::secureRandomBytesCallback, nullptr, m_control.transfer, 16) != NI_OK)
    {
        return false;
    }
    m_control.key = reinterpret_cast<const uint8_t*>("fixture");
    m_control.keySize = 7;
    if (m_completed == 0)
    {
        m_control.total = m_expected.size();
        if (NetInterface::sha256(m_expected.data(), static_cast<uint32_t>(m_expected.size()), m_control.hash, 32) != NI_OK)
        {
            return false;
        }
    }
    uint8_t body[2680] = {};
    uint32_t required = 0;
    return NetInterfaceFile::encodeControl(m_control, body, sizeof(body), required) == NI_OK &&
           m_sender->beginRequest(4, m_control.operation, 8000, m_request) == NI_OK &&
           m_sender->postRequest(m_request, body, required) == NI_OK;
}

void NetFileGatewayProbe::onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk)
{
    if (m_finishing || m_bad)
    {
        return;
    }
    if (m_server || m_ready || m_closed || generation == 0 || maxRequests == 0 || maxChunk == 0)
    {
        m_bad = true;
        return;
    }
    m_generation = generation;
    m_ready = true;
    m_bad = !openFile();
}

void NetFileGatewayProbe::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type, uint32_t status,
                                          const uint8_t* data, uint32_t size)
{
    (void)generation;
    if (m_finishing)
    {
        return;
    }
    m_bad = m_bad || requestId != m_request || product != 4 || type != m_control.operation || status != NI_RPC_SUCCESS ||
            NetInterfaceFile::parseInfo(data, size, m_info) != NI_OK || m_info.total != m_expected.size() ||
            std::memcmp(m_info.transfer, m_control.transfer, 16) != 0;
    if (m_bad)
    {
        return;
    }
    m_flow.reset(new NetFileTransfer());
    m_bad = m_flow->start(m_io, m_file, m_info, 4, m_completed == 0, m_part.c_str(), m_final.c_str(), now()) != NI_OK;
    if (!m_bad)
    {
        m_file = 0;
    }
}

bool NetFileGatewayProbe::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    (void)generation;
    if (m_finishing)
    {
        return true;
    }
    if (!m_flow)
    {
        m_bad = true;
        return true;
    }
    const int32_t result = m_flow->accept(frame);
    if (result == NI_LIMIT_EXCEEDED)
    {
        return false;
    }
    m_bad = m_bad || result < 0;
    return true;
}

void NetFileGatewayProbe::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    ++m_closeCount;
    m_bad = m_bad || m_server || !m_ready || generation == 0 || generation != m_generation ||
        m_closed || reason != NI_OK || detail != 0 || m_completed != 2;
    m_closed = true;
}

void NetFileGatewayProbe::onServiceReady(uint64_t endpoint)
{
    if (m_finishing)
    {
        return;
    }
    if (!m_server || m_bad || m_ready || m_closed || endpoint == 0)
    {
        m_bad = true;
        return;
    }
    m_generation = endpoint;
    m_ready = true;
    std::printf("FILE_SERVICE_READY\n");
    std::fflush(stdout);
}

bool NetFileGatewayProbe::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    if (m_finishing || m_bad)
    {
        return true;
    }
    if (frame.m_kind == NI_DATA || frame.m_kind == NI_DATA_ACK || frame.m_kind == NI_EVENT)
    {
        if (!m_flow || origin.m_endpoint != m_origin.m_endpoint || std::memcmp(origin.m_device, m_origin.m_device, 16) != 0)
        {
            m_bad = true;
            return true;
        }
        const int32_t result = m_flow->accept(frame);
        if (result == NI_LIMIT_EXCEEDED)
        {
            return false;
        }
        m_bad = m_bad || result < 0;
        return true;
    }
    if (m_flow && !m_flow->done())
    {
        return false;
    }
    NetInterfaceRpcView rpc = {};
    NetInterfaceFileControl control = {};
    if (m_completed >= 2 || m_openJob != 0 || frame.m_kind != NI_REQUEST || frame.m_productId != 4 ||
        frame.m_messageType != static_cast<uint32_t>(m_completed == 0 ? NI_FILE_OPEN_UPLOAD : NI_FILE_OPEN_DOWNLOAD) ||
        NetInterfaceRpc::parse(frame, rpc) != NI_OK || rpc.m_parent != 0 ||
        NetInterfaceFile::parseControl(frame.m_messageType, rpc.m_data, rpc.m_size, control) != NI_OK || control.keySize != 7 ||
        std::memcmp(control.key, "fixture", 7) != 0 || origin.m_platform != 1 || origin.m_device[0] != 0x42)
    {
        m_bad = true;
        return true;
    }
    m_control = control;
    m_control.key = nullptr;
    m_control.authorization = nullptr;
    m_outer = frame;
    m_outer.m_payload = nullptr;
    m_origin = origin;
    m_flow.reset();
    m_bad = !openFile();
    return true;
}

void NetFileGatewayProbe::onServiceClosed(int32_t reason)
{
    ++m_closeCount;
    m_bad = m_bad || !m_server || !m_ready || m_generation == 0 || m_closed ||
        reason != NI_OK || m_completed != 2;
    m_closed = true;
}

void NetFileGatewayProbe::pollFiles()
{
    if (m_io.released())
    {
        return;
    }
    if ((m_finishing || m_bad) && m_flow && !m_flow->done())
    {
        m_flow->cancel();
    }
    NetFileIoResult result = {};
    int32_t queued = NI_NEED_MORE;
    while ((queued = m_io.peek(result)) == NI_READY)
    {
        if (result.id == m_openJob)
        {
            m_openJob = 0;
            m_file = result.file;
            const bool cancelledOpen = m_finishing && result.result == NI_CANCELLED;
            m_bad = m_bad || (!cancelledOpen && (result.result != NI_OK || result.file == 0));
            if (!m_finishing && !m_bad && m_server)
            {
                std::memset(&m_info, 0, sizeof(m_info));
                m_info.direction = m_completed == 0 ? 1 : 2;
                m_info.state = NI_FILE_TRANSFERRING;
                m_info.chunk = 1024;
                m_info.window = 2;
                m_info.total = m_expected.size();
                m_info.stream = m_completed + 1;
                m_info.expiresUtc = static_cast<uint64_t>(std::time(nullptr)) + 60;
                std::memcpy(m_info.transfer, m_control.transfer, 16);
                m_bad = NetInterface::entropyBytes(CSystem::secureRandomBytesCallback, nullptr, m_info.token, 32) != NI_OK ||
                        NetInterface::sha256(m_expected.data(), static_cast<uint32_t>(m_expected.size()), m_info.hash, 32) != NI_OK ||
                        (m_completed == 0 && (m_control.total != m_info.total || std::memcmp(m_control.hash, m_info.hash, 32) != 0)) ||
                        (m_completed == 1 && result.length != m_info.total);
                if (!m_bad)
                {
                    uint8_t metadata[160];
                    uint32_t required = 0;
                    m_reply.resize(176);
                    m_bad = NetInterfaceFile::encodeInfo(m_info, metadata, sizeof(metadata)) != NI_OK ||
                            NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, metadata, sizeof(metadata), m_reply.data(), 176,
                                                    required) != NI_OK;
                    m_flow.reset(new NetFileTransfer());
                    m_bad =
                        m_bad || m_flow->start(m_io, m_file, m_info, 4, m_completed == 1, m_part.c_str(), m_final.c_str(), now()) != NI_OK;
                    if (!m_bad)
                    {
                        m_file = 0;
                        m_replyPending = true;
                    }
                }
            }
            else if (!m_finishing && !m_bad)
            {
                m_bad = !sendOpen();
            }
        }
        else
        {
            // 即使已有失败，仍须把已接纳任务的真实结果交还流，不能短路必要的结算。
            const bool handled = m_flow && m_flow->onIoResult(result);
            m_bad = m_bad || !handled || (result.result < 0 && result.result != NI_CANCELLED);
        }
        const int32_t consumed = m_io.consume(result.id);
        if (consumed != NI_OK)
        {
            // 不在同一次调用中无限peek同一条；保留失败及队列所有权供收尾继续处理。
            m_bad = true;
            break;
        }
    }
    if (queued != NI_READY && queued != NI_NEED_MORE)
    {
        m_bad = true;
    }
    if (m_finishing || m_bad)
    {
        if (m_flow && !m_flow->done())
        {
            m_flow->cancel();
            const int32_t progress = m_flow->poll(now());
            m_bad = m_bad || (progress < 0 && progress != NI_CANCELLED);
        }
        return;
    }
    if (m_replyPending)
    {
        NetInterfaceFrame reply = m_outer;
        reply.m_kind = NI_RESPONSE;
        reply.m_payload = m_reply.data();
        reply.m_payloadSize = static_cast<uint32_t>(m_reply.size());
        const int32_t sent = m_service->send(reply);
        if (sent == NI_LIMIT_EXCEEDED)
        {
            return;
        }
        m_bad = sent != NI_OK;
        if (m_bad)
        {
            return;
        }
        m_replyPending = false;
        NetInterface::wipe(m_reply.data(), static_cast<uint32_t>(m_reply.size()));
        m_reply.clear();
    }
    if (!m_flow || m_completed >= 2)
    {
        return;
    }
    m_bad = m_flow->poll(now()) < 0;
    if (m_bad)
    {
        return;
    }
    NetInterfaceFrame output = {};
    if (m_flow->peekOutput(output) == NI_READY)
    {
        const int32_t sent = m_server ? m_service->send(output) :
            (m_completed == 0 ? m_sender->sendData(output) : m_sender->postData(output));
        if (sent != NI_LIMIT_EXCEEDED)
        {
            m_bad = sent != NI_OK || m_flow->consumeOutput() != NI_OK;
        }
    }
    if (!m_bad && m_flow->done())
    {
        NetInterfaceFileInfo snapshot = {};
        int32_t state = 0;
        m_flow->snapshot(snapshot, state);
        m_bad = state != NI_READY || snapshot.offset != m_expected.size();
        if (!m_bad)
        {
            ++m_completed;
            std::printf("FILE_DIRECTION_COMPLETE count=%u\n", m_completed);
            std::fflush(stdout);
            if (!m_server && m_completed == 1)
            {
                m_flow.reset();
                m_bad = !openFile();
            }
            if (m_server && m_completed == 1)
            {
                m_flow.reset();
            }
            if (m_completed == 2)
            {
                m_finishAt = now() + 1000;
            }
        }
    }
}

int NetFileGatewayProbe::run(bool server, int32_t pid)
{
    NetFileGatewayProbe probe(server);
    if (probe.m_bad)
    {
        return 80;
    }
    ProcessWork& work = ProcessWork::instance();
    if (server)
    {
        if (!work.addProcessReceiveCallback(&probe.m_inbox)) { return 82; }
        probe.m_service.reset(new NetSenderService(probe.m_inbox));
    }
    else
    {
        probe.m_sender = &NetSenderTestClient<NetSender, NetSenderClient>::instance();
        if (probe.m_sender->prepareGateway() != NI_OK)
        {
            return 81;
        }
    }
    if (server)
    {
        probe.m_receiving = work.initReceive(16452, 64);
        if (!probe.m_receiving)
        {
            work.uninitReceive();
            return 82;
        }
    }
    int32_t connected = NI_INVALID_STATE;
    if (server)
    {
        connected = probe.m_service->connectManaged(pid, 4, NetServerEnrollment::proof, nullptr, &probe);
    }
    else
    {
        NetSenderGatewayOptions options = {};
        options.m_localGatewayPid = 0;
        if (NetSenderDesktopBackend::configureGateway(*probe.m_sender, pid) != NI_OK)
        {
            throw std::runtime_error("desktop gateway backend configuration");
        }
        options.m_network.structSize = sizeof(NetWorkClientOptions);
        options.m_network.version = 1;
        options.m_network.platform = 1;
        options.m_network.capabilities = 7;
        options.m_network.maxRequests = 4;
        options.m_network.maxChunk = 4096;
        options.m_network.handshakeTimeoutMs = 5000;
        std::memset(options.m_network.device, 0x42, 16);
        connected = probe.m_sender->connectServiceGateway(4, options, &probe);
    }
    const uint64_t deadline = now() + 20000;
    while (connected == NI_OK && !probe.m_bad && !probe.m_closed && now() < deadline)
    {
        if (server)
        {
            probe.m_service->poll();
        }
        else
        {
            probe.m_sender->pollGateway();
        }
        if (probe.m_ready)
        {
            probe.pollFiles();
        }
        if (probe.m_completed == 2 && now() >= probe.m_finishAt)
        {
            if (server)
            {
                break;
            }
            probe.m_sender->closeGateway(0);
        }
        Sleep(1);
    }
    const bool completed = connected == NI_OK && probe.m_completed == 2 && !probe.m_bad &&
        (server || probe.m_closed) && now() < deadline;
    if (!server && completed)
    {
        NetNativeFileTestOwner file;
        std::vector<uint8_t> bytes(probe.m_expected.size());
        uint32_t read = 0;
        probe.m_bad = !((file.m_handle = CSystem::openFileHandle(probe.m_final.c_str(), 1)) != -1) || !CSystem::readFileHandle(file.m_handle, 0, bytes.data(), static_cast<uint32_t>(bytes.size()), &read) ||
                      read != bytes.size() || bytes != probe.m_expected || !CSystem::closeFileHandle(&file.m_handle);
    }
    std::printf("FILE_GATEWAY_RESULT completed=%u bad=%u\n", probe.m_completed, probe.m_bad ? 1 : 0);
    const bool finished = probe.finish();
    return completed && finished && probe.m_closed && probe.m_closeCount == 1 ? 0 : 83;
}

#endif