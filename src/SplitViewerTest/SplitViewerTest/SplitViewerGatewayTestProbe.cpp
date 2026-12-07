#include "SplitViewerGatewayTestProbe.h"

SplitViewerGatewayTestReply::SplitViewerGatewayTestReply() :
m_generation(0),
m_request(0),
m_product(0),
m_operation(0),
m_status(0)
{

}

SplitViewerGatewayTestProbe::SplitViewerGatewayTestProbe() :
m_bad(false),
m_generation(0),
m_closed(0)
{

}

NetInterfaceClientCallbacks SplitViewerGatewayTestProbe::callbacks()
{
    NetInterfaceClientCallbacks value = {};
    value.structSize = sizeof(value);
    value.version = 1;
    value.context = this;
    value.ready = ready;
    value.result = result;
    value.frame = frame;
    value.closed = closed;
    return value;
}

bool SplitViewerGatewayTestProbe::take(uint64_t request, SplitViewerGatewayTestReply& reply)
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    const auto found = m_replies.find(request);
    if (found == m_replies.end())
    {
        return false;
    }
    reply = found->second;
    m_replies.erase(found);
    return true;
}

void SplitViewerGatewayTestProbe::ready(void* context, uint64_t generation, uint32_t requests, uint32_t chunk)
{
    auto* probe = static_cast<SplitViewerGatewayTestProbe*>(context);
    if (generation == 0 || requests == 0 || requests > 128 || chunk < 1024 || chunk > 65536)
    {
        probe->m_bad.store(true);
    }
    probe->m_generation.store(generation);
}

void SplitViewerGatewayTestProbe::result(void* context, uint64_t generation, uint64_t request, uint32_t product,
    uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    auto* probe = static_cast<SplitViewerGatewayTestProbe*>(context);
    const std::lock_guard<std::mutex> lock(probe->m_mutex);
    if (probe->m_seen.size() >= 64 || !probe->m_seen.insert(request).second ||
        size > 8192 || (size != 0 && bytes == nullptr))
    {
        probe->m_bad.store(true);
        return;
    }
    SplitViewerGatewayTestReply reply;
    reply.m_generation = generation;
    reply.m_request = request;
    reply.m_product = product;
    reply.m_operation = operation;
    reply.m_status = status;
    if (size != 0)
    {
        reply.m_bytes.assign(bytes, bytes + size);
    }
    probe->m_replies.insert(std::make_pair(request, reply));
}

int32_t SplitViewerGatewayTestProbe::frame(void* context, uint64_t generation, const NetInterfaceFrame* value)
{
    (void)generation;
    (void)value;
    static_cast<SplitViewerGatewayTestProbe*>(context)->m_bad.store(true);
    return 1;
}

void SplitViewerGatewayTestProbe::closed(void* context, uint64_t generation, int32_t reason, int32_t detail)
{
    (void)generation;
    (void)reason;
    (void)detail;
    ++static_cast<SplitViewerGatewayTestProbe*>(context)->m_closed;
}