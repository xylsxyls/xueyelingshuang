#include "CookGatewayWorker.h"
#include "CookGatewayWire.h"
#include "Config.h"
#include "LogManager/LogManagerAPI.h"
#include <chrono>

CookGatewayWorker::CookGatewayWorker(CookApiService& api, CookGatewayQueue& queue,
    const std::shared_ptr<CookGatewayCall>& call) :
m_api(api),
m_queue(queue),
m_call(call),
m_exit(false)
{
}

void CookGatewayWorker::doTask()
{
    CookGatewayReply reply;
    reply.m_call = m_call;
    std::string timingRoute;
    uint64_t businessMs = 0;
    size_t responseBytes = 0;
    const uint64_t began = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    try
    {
        if (m_exit.load() || m_queue.m_stop.load() || m_call->m_cancelled.load() || began >= m_call->m_deadline)
        {
            m_call->m_cancelled.store(true);
            reply.m_status = NI_RPC_CANCELLED;
        }
        else
        {
            HttpRequest request;
            if (NetInterfaceFile::isControl(m_call->m_type) && m_call->m_identity.m_category == COOK_USER_INVALID)
            {
                reply.m_status = NI_RPC_FAILED;
            }
            else if (m_call->m_type == NI_FILE_OPEN_UPLOAD)
            {
                NetInterfaceFileControl control = {};
                if (NetInterfaceFile::parseControl(m_call->m_type, m_call->m_body.data(),
                    static_cast<uint32_t>(m_call->m_body.size()), control) != NI_OK)
                {
                    reply.m_status = NI_RPC_FAILED;
                }
                else
                {
                    const std::string key(reinterpret_cast<const char*>(control.key), control.keySize);
                    if (key.size() != 39 || key.compare(0, 7, "upload/") != 0 ||
                        key.substr(7).find_first_not_of("0123456789abcdefABCDEF") != std::string::npos ||
                        !m_api.reserveGatewayUpload(m_call->m_identity.m_userId, key.substr(7), control.total, m_call->m_filePath))
                    {
                        reply.m_status = NI_RPC_FAILED;
                    }
                    else
                    {
                        m_call->m_uploadId = key.substr(7);
                    }
                }
            }
            else if (m_call->m_type == NI_FILE_QUERY || m_call->m_type == NI_FILE_CANCEL)
            {
                // 文件控制状态只由网络执行者修改。
            }
            else if (CookGatewayWire::request(*m_call, request) != NI_OK)
            {
                reply.m_status = NI_RPC_FAILED;
            }
            else
            {
                const bool media = m_call->m_type == COOK_GATEWAY_FILE_INFO || m_call->m_type == NI_FILE_OPEN_DOWNLOAD;
                const std::shared_ptr<std::atomic<bool>> cancelled(m_call, &m_call->m_cancelled);
                HttpResponse response = m_api.handleGateway(request, m_call->m_identity,
                    CookGatewayWire::nickname(*m_call), media ? &m_call->m_filePath : nullptr, cancelled);
                const uint64_t ended = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count());
                response.setHeader("X-Cook-Queue-Ms", std::to_string(began - m_call->m_acceptedAt));
                response.setHeader("X-Cook-Admission-Ms", std::to_string(m_call->m_enqueuedAt - m_call->m_acceptedAt));
                response.setHeader("X-Cook-Dispatch-Ms", std::to_string(began - m_call->m_enqueuedAt));
                response.setHeader("X-Cook-Work-Ms", std::to_string(ended - began));
                response.setHeader("X-Cook-Response-Bytes", std::to_string(response.m_body.size()));
                businessMs = ended - began;
                if (g_config.m_traceRequests || businessMs > 10 || began - m_call->m_acceptedAt > 10 || response.m_statusCode >= 400)
                {
                    timingRoute = request.m_uri;
                    responseBytes = response.m_body.size();
                }
                if (m_call->m_type == NI_FILE_OPEN_DOWNLOAD)
                {
                    if (response.m_statusCode != 200 || m_call->m_filePath.empty())
                    {
                        reply.m_status = NI_RPC_FAILED;
                    }
                }
                else if (CookGatewayWire::response(response, m_call->m_proof, reply.m_body) != NI_OK)
                {
                    reply.m_status = NI_RPC_FAILED;
                }
            }
        }
    }
    catch (...)
    {
        LOGERROR("Cook gateway request failed epoch=%llu root=%llu type=%u", m_call->m_epoch, m_call->m_root, m_call->m_type);
        reply.m_status = NI_RPC_FAILED;
        reply.m_body.clear();
    }
    m_queue.publish(reply);
    if (!timingRoute.empty())
    {
        LOGINFO("Cook request timing root=%llu uri=%s queueMs=%llu workMs=%llu admissionMs=%llu dispatchMs=%llu bytes=%llu",
            m_call->m_root, timingRoute.c_str(), began - m_call->m_acceptedAt, businessMs,
            m_call->m_enqueuedAt - m_call->m_acceptedAt, began - m_call->m_enqueuedAt, static_cast<uint64_t>(responseBytes));
    }
    m_queue.m_activeTasks.fetch_sub(1);
}

void CookGatewayWorker::stopTask()
{
    m_exit.store(true);
    m_call->m_cancelled.store(true);
}
