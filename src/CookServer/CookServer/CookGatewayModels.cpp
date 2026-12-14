#include "CookGatewayModels.h"
#include "CookGatewayExecution.h"
#include <algorithm>

CookGatewayIdentity::CookGatewayIdentity() :
m_product(0),
m_serverUtc(0),
m_sessionExpires(0),
m_vipUntil(0),
m_vipLevel(0),
m_category(COOK_USER_INVALID)
{
}

CookGatewayCall::CookGatewayCall(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin, uint64_t nowMs,
                                 const NetInterfaceRpcView& rpc) :
m_root(frame.m_requestId),
m_type(frame.m_messageType),
m_epoch(0),
m_deadline(nowMs + rpc.m_value),
m_acceptedAt(nowMs),
m_enqueuedAt(nowMs),
m_origin(origin),
m_cancelled(false), m_resultStatus(NI_RPC_FAILED), m_resultReady(false)
{
    if (rpc.m_size != 0)
    {
        m_body.assign(rpc.m_data, rpc.m_data + rpc.m_size);
    }
}

CookGatewayCall::~CookGatewayCall()
{
    NetInterface::wipe(m_body.empty() ? nullptr : m_body.data(), static_cast<uint32_t>(m_body.size()));
    NetInterface::wipe(m_proof.empty() ? nullptr : m_proof.data(), static_cast<uint32_t>(m_proof.size()));
}

CookGatewayReply::CookGatewayReply() :
m_status(NI_RPC_SUCCESS)
{
}

CookGatewayQueue::CookGatewayQueue() :
m_input(false), m_completed(false), m_bytes(0),
m_count(0),
m_stop(false),
m_done(true),
m_activeTasks(0),
m_networkDone(true),
m_endpoint(0)
{
}

bool CookGatewayQueue::initialize()
{
    if (!configureCookGatewayExecution()) return false;
    m_execution.reset(new NetExecution);
    if (m_execution->status() != NI_OK) return false;
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = 64;
    return m_input.configurePool(config) == LockFreeQueueSuccess && m_input.tryInit() == LockFreeQueueSuccess;
}

void CookGatewayQueue::publish(CookGatewayReply& reply)
{
    reply.m_call->m_resultBody.swap(reply.m_body);
    reply.m_call->m_resultStatus = reply.m_status;
    reply.m_call->m_resultReady.store(true);
    m_completed.store(true);
    m_execution->wake();
}

void CookGatewayQueue::collect(std::deque<CookGatewayReply>& output)
{
    if (!m_completed.exchange(false)) return;
    for (auto& call : m_running)
    {
        if (!call || !call->m_resultReady.load()) continue;
        output.emplace_back();
        CookGatewayReply& reply = output.back();
        m_bytes -= call->m_body.size();
        --m_count;
        reply.m_status = call->m_resultStatus;
        reply.m_body.swap(call->m_resultBody);
        reply.m_call.swap(call);
    }
}

CookGatewayConfiguration::CookGatewayConfiguration() :
m_enabled(true),
m_legacyHttp(false),
m_product(100),
m_gatewayPid(0),
m_protocol(3),
m_runForMs(0),
#ifdef _WIN32
m_gatewayProcess("NetServerManager1.2.exe"),
#else
m_gatewayProcess("NetServerManager1.2"),
#endif
m_hostname("localhost")
{
    std::fill(m_secret, m_secret + sizeof(m_secret), static_cast<uint8_t>(0));
}

CookGatewayConfiguration::~CookGatewayConfiguration()
{
    NetInterface::wipe(m_secret, sizeof(m_secret));
}

CookGatewayAuthentication::CookGatewayAuthentication() :
m_operation(0),
m_sent(false)
{
}
