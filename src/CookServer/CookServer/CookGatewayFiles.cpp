#include "CookGatewayFiles.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CookApiService.h"
#include <algorithm>
#include <cstring>
#include <ctime>

CookGatewayFile::CookGatewayFile() :
m_info(),
m_job(0),
m_file(0),
m_phase(0),
m_failure(0),
m_granted(false),
m_replied(false),
m_uploadEnded(false),
m_notified(false)
{
}

CookGatewayFile::~CookGatewayFile()
{
    NetInterface::wipe(reinterpret_cast<uint8_t*>(&m_info), sizeof(m_info));
}

CookGatewayFiles::CookGatewayFiles(NetFileIo& io, CookApiService& api, uint32_t product) :
m_io(io),
m_api(api),
m_product(product),
m_lastStream(0)
{
}

size_t CookGatewayFiles::count(uint64_t endpoint) const
{
    size_t result = 0;
    for (const auto& file : m_files)
    {
        if (!endpoint || file->m_call->m_origin.m_endpoint == endpoint)
        {
            ++result;
        }
    }
    return result;
}

void CookGatewayFiles::prepare(const CookGatewayReply& reply)
{
    std::shared_ptr<CookGatewayFile> file(new CookGatewayFile());
    file->m_call = reply.m_call;
    NetInterfaceFileControl control = {};
    if (NetInterfaceFile::parseControl(reply.m_call->m_type, reply.m_call->m_body.data(),
                                       static_cast<uint32_t>(reply.m_call->m_body.size()), control) != NI_OK ||
        reply.m_status != NI_RPC_SUCCESS || reply.m_call->m_cancelled.load() || reply.m_call->m_filePath.empty())
    {
        file->m_failure = NI_CANCELLED;
    }
    file->m_info.direction = reply.m_call->m_type == NI_FILE_OPEN_UPLOAD ? 1 : 2;
    file->m_info.total = control.total;
    file->m_info.chunk = (std::min)(control.chunk, UINT32_C(65536));
    file->m_info.window = (std::min)(control.window, UINT32_C(4));
    std::memcpy(file->m_info.transfer, control.transfer, 16);
    std::memcpy(file->m_info.hash, control.hash, 32);
    m_files.push_back(file);
}

int32_t CookGatewayFiles::submit(CookGatewayFile& file, uint32_t operation)
{
    NetFileIoRequest request = {};
    int32_t result = m_io.nextRequestId(request.id);
    if (result != NI_OK)
    {
        return result;
    }
    request.operation = operation;
    request.file = file.m_file;
    request.path = file.m_call->m_filePath.c_str();
    result = m_io.submit(request);
    if (result == NI_OK)
    {
        file.m_job = request.id;
        file.m_phase = operation;
    }
    return result;
}

int32_t CookGatewayFiles::start(CookGatewayFile& file, uint64_t nowMs)
{
    if (m_lastStream == UINT64_MAX)
    {
        return NI_LIMIT_EXCEEDED;
    }
    file.m_info.state = NI_FILE_TRANSFERRING;
    file.m_info.stream = ++m_lastStream;
    const uint64_t utc = static_cast<uint64_t>(std::time(nullptr));
    if (file.m_call->m_identity.m_sessionExpires <= 0 || static_cast<uint64_t>(file.m_call->m_identity.m_sessionExpires) <= utc)
    {
        return NI_TIMEOUT;
    }
    file.m_info.expiresUtc = (std::min)(utc + 600, static_cast<uint64_t>(file.m_call->m_identity.m_sessionExpires));
    const std::string& generation = file.m_call->m_identity.m_generation;
    if (generation.size() != 32)
    {
        return NI_PROTOCOL_ERROR;
    }
    for (size_t index = 0; index < 16; ++index)
    {
        const char a = generation[index * 2];
        const char b = generation[index * 2 + 1];
        file.m_info.scope[index] = static_cast<uint8_t>((a <= '9' ? a - '0' : a - 'a' + 10) * 16 + (b <= '9' ? b - '0' : b - 'a' + 10));
    }
    int32_t result = NetInterface::entropyBytes(CSystem::secureRandomBytesCallback, nullptr, file.m_info.token, 32);
    if (result != NI_OK)
    {
        return result;
    }
    file.m_flow.reset(new NetFileTransfer());
    result = file.m_flow->start(m_io, file.m_file, file.m_info, m_product, file.m_info.direction == 2, file.m_call->m_filePath.c_str(),
                                nullptr, nowMs);
    if (result == NI_OK)
    {
        file.m_file = 0;
        file.m_phase = 100;
    }
    else
    {
        file.m_flow.reset();
    }
    return result;
}

bool CookGatewayFiles::accept(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    for (const auto& file : m_files)
    {
        if (file->m_info.stream != frame.m_requestId || !file->m_flow)
        {
            continue;
        }
        const NetInterfaceOrigin& expected = file->m_call->m_origin;
        if (frame.m_productId != m_product || origin.m_endpoint != expected.m_endpoint || origin.m_platform != expected.m_platform ||
            std::memcmp(origin.m_device, expected.m_device, 16) != 0)
        {
            return true;
        }
        if (frame.m_kind == NI_CANCEL)
        {
            file->m_flow->cancel();
            return true;
        }
        const int32_t result = file->m_flow->accept(frame);
        return result != NI_LIMIT_EXCEEDED;
    }
    return true;
}

void CookGatewayFiles::granted(uint64_t root)
{
    for (const auto& file : m_files)
    {
        if (file->m_call->m_root == root)
        {
            file->m_granted = true;
            NetInterface::wipe(file->m_call->m_body.empty() ? nullptr : file->m_call->m_body.data(),
                             static_cast<uint32_t>(file->m_call->m_body.size()));
            NetInterface::wipe(file->m_call->m_proof.empty() ? nullptr : file->m_call->m_proof.data(),
                             static_cast<uint32_t>(file->m_call->m_proof.size()));
            file->m_call->m_body.clear();
            file->m_call->m_proof.clear();
        }
    }
}

void CookGatewayFiles::cancel()
{
    for (const auto& file : m_files)
    {
        file->m_failure = NI_CANCELLED;
        if (file->m_flow)
        {
            file->m_flow->cancel();
        }
    }
}

bool CookGatewayFiles::done() const
{
    return m_files.empty();
}

void CookGatewayFiles::control(CookGatewayReply& reply)
{
    NetInterfaceFileControl control = {};
    if (NetInterfaceFile::parseControl(reply.m_call->m_type, reply.m_call->m_body.data(),
                                       static_cast<uint32_t>(reply.m_call->m_body.size()), control) != NI_OK)
    {
        reply.m_status = NI_RPC_FAILED;
        return;
    }
    for (const auto& file : m_files)
    {
        if (!file->m_granted || file->m_call->m_identity.m_userId != reply.m_call->m_identity.m_userId ||
            file->m_call->m_identity.m_generation != reply.m_call->m_identity.m_generation ||
            file->m_call->m_origin.m_endpoint != reply.m_call->m_origin.m_endpoint ||
            !NetInterfaceFile::equal(file->m_info.transfer, control.transfer, 16) ||
            !NetInterfaceFile::equal(file->m_info.token, control.token, 32))
        {
            continue;
        }
        int32_t result = 0;
        NetInterfaceFileInfo info = file->m_info;
        if (file->m_flow)
        {
            file->m_flow->snapshot(info, result);
        }
        if (reply.m_call->m_type == NI_FILE_CANCEL)
        {
            file->m_failure = NI_CANCELLED;
            if (file->m_flow)
            {
                file->m_flow->cancel();
            }
            info.state = NI_FILE_CANCELLED;
            info.stream = 0;
        }
        reply.m_body.resize(160);
        if (NetInterfaceFile::encodeInfo(info, reply.m_body.data(), 160) != NI_OK)
        {
            reply.m_status = NI_RPC_FAILED;
        }
        return;
    }
    // 重启/掉线后没有跨进程持久检查点，调用方重新开始，不能伪造可恢复前缀。
    reply.m_status = NI_RPC_FAILED;
}

void CookGatewayFiles::poll(NetSenderService* service, uint64_t nowMs, std::deque<CookGatewayReply>& replies)
{
    NetFileIoResult result = {};
    for (uint32_t step = 0; step < 32 && m_io.peek(result) == NI_READY; ++step)
    {
        for (const auto& file : m_files)
        {
            if (file->m_job == result.id)
            {
                file->m_job = 0;
                if (result.result != NI_OK)
                {
                    file->m_failure = result.result;
                }
                if (result.operation == NET_FILE_IO_OPEN_READ || result.operation == NET_FILE_IO_OPEN_WRITE)
                {
                    file->m_file = result.file;
                    if (file->m_info.direction == 2)
                    {
                        file->m_info.total = result.length;
                    }
                    if (file->m_info.total > UINT64_C(104857600))
                    {
                        file->m_failure = NI_LIMIT_EXCEEDED;
                    }
                }
                else if (result.operation == NET_FILE_IO_HASH)
                {
                    if (result.size != 32)
                    {
                        file->m_failure = NI_PROTOCOL_ERROR;
                    }
                    else
                    {
                        std::memcpy(file->m_info.hash, result.bytes, 32);
                    }
                }
                else if (result.operation == NET_FILE_IO_CLOSE)
                {
                    file->m_file = 0;
                }
                break;
            }
            if (file->m_flow && file->m_flow->onIoResult(result))
            {
                break;
            }
        }
        m_io.consume(result.id);
    }
    for (auto entry = m_files.begin(); entry != m_files.end();)
    {
        CookGatewayFile& file = **entry;
        if (!service || file.m_call->m_cancelled.load() || (!file.m_granted && nowMs >= file.m_call->m_deadline))
        {
            file.m_failure = NI_CANCELLED;
        }
        if (file.m_failure && file.m_flow)
        {
            file.m_flow->cancel(file.m_failure);
        }
        if (!file.m_job && !file.m_flow)
        {
            int32_t submitted = NI_NEED_MORE;
            if (file.m_failure && file.m_file)
            {
                submitted = submit(file, NET_FILE_IO_CLOSE);
            }
            else if (!file.m_failure && !file.m_file)
            {
                submitted = submit(file, file.m_info.direction == 2 ? NET_FILE_IO_OPEN_READ : NET_FILE_IO_OPEN_WRITE);
            }
            else if (!file.m_failure && file.m_info.direction == 2 && file.m_phase != NET_FILE_IO_HASH)
            {
                submitted = submit(file, NET_FILE_IO_HASH);
            }
            else if (!file.m_failure)
            {
                submitted = start(file, nowMs);
            }
            if (submitted < 0 && submitted != NI_LIMIT_EXCEEDED)
            {
                file.m_failure = submitted;
            }
        }
        if (!file.m_replied && (file.m_flow || file.m_failure))
        {
            CookGatewayReply reply;
            reply.m_call = file.m_call;
            if (file.m_failure)
            {
                reply.m_status = NI_RPC_FAILED;
            }
            else
            {
                reply.m_body.resize(160);
                if (NetInterfaceFile::encodeInfo(file.m_info, reply.m_body.data(), 160) != NI_OK)
                {
                    file.m_failure = NI_PROTOCOL_ERROR;
                    reply.m_status = NI_RPC_FAILED;
                }
            }
            replies.push_back(std::move(reply));
            file.m_replied = true;
        }
        if (file.m_flow && (file.m_granted || file.m_failure))
        {
            const int32_t progress = file.m_flow->poll(nowMs);
            if (progress < 0)
            {
                file.m_failure = progress;
            }
            NetInterfaceFrame frame = {};
            if (service && !file.m_failure && file.m_flow->peekOutput(frame) == NI_READY)
            {
                NetInterfaceFileAck ack = {};
                uint8_t failed[88] = {};
                bool ready = true;
                if (file.m_info.direction == 1 && NetInterfaceFile::parseAck(frame, ack) == NI_OK && ack.flags == 1 && !file.m_uploadEnded)
                {
                    const int32_t committed =
                        m_api.tryFinishGatewayUpload(file.m_call->m_identity.m_userId, file.m_call->m_uploadId, file.m_info.total, true);
                    ready = committed != NI_NEED_MORE;
                    if (ready)
                    {
                        file.m_uploadEnded = true;
                        if (committed != NI_OK)
                        {
                            ack.flags = 2;
                            ack.result = committed;
                            NetInterfaceFile::encodeAck(ack, failed, sizeof(failed));
                            frame.m_payload = failed;
                            frame.m_payloadSize = sizeof(failed);
                        }
                    }
                }
                if (ready)
                {
                    const int32_t sent = service->send(frame);
                    if (sent == NI_OK)
                    {
                        file.m_flow->consumeOutput();
                    }
                    else if (sent != NI_LIMIT_EXCEEDED)
                    {
                        file.m_failure = sent;
                        file.m_flow->cancel(sent);
                    }
                }
            }
        }
        const bool settled = file.m_job == 0 && file.m_file == 0 && (file.m_flow ? file.m_flow->done() : file.m_failure != 0);
        if (file.m_failure && file.m_granted && service && !file.m_notified)
        {
            NetInterfaceFrame cancelFrame = {};
            cancelFrame.m_kind = NI_CANCEL;
            cancelFrame.m_productId = m_product;
            cancelFrame.m_requestId = file.m_info.stream;
            cancelFrame.m_messageType = NI_FILE_DATA_TYPE;
            file.m_notified = service->send(cancelFrame) == NI_OK;
        }
        if (settled && !file.m_call->m_uploadId.empty() && !file.m_uploadEnded)
        {
            const int32_t ended =
                m_api.tryFinishGatewayUpload(file.m_call->m_identity.m_userId, file.m_call->m_uploadId, file.m_info.total, false);
            file.m_uploadEnded = ended != NI_NEED_MORE;
        }
        if (settled && (file.m_call->m_uploadId.empty() || file.m_uploadEnded) &&
            (!file.m_failure || !file.m_granted || !service || file.m_notified))
        {
            entry = m_files.erase(entry);
        }
        else
        {
            ++entry;
        }
    }
}