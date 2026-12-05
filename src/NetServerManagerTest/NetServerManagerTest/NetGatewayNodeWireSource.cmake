cmake_minimum_required(VERSION 3.15)
# The white-box test observes FIFO submissions and controls the monotonic clock during drain tests.
# The production class definition, callers, queue accounting and failure handling are used verbatim.
file(READ "${INPUT}" source)
function(observe original observed)
    string(FIND "${source}" "${original}" first)
    string(FIND "${source}" "${original}" last REVERSE)
    if(first EQUAL -1 OR NOT first EQUAL last)
        message(FATAL_ERROR "Expected exactly one observation point: ${original}")
    endif()
    string(REPLACE "${original}" "${observed}" source "${source}")
    set(source "${source}" PARENT_SCOPE)
endfunction()

observe([=[const int32_t sent = sendRecord(direction == 0 ? route.m_service : route.m_client, record);]=] [=[NetGatewayWireReceiver* receiver = NetGatewayWireReceiver::current(*this);
                const int32_t sent = receiver ? receiver->submit(direction == 0 ? route.m_service : route.m_client, record) : sendRecord(direction == 0 ? route.m_service : route.m_client, record);]=])

observe([=[const int32_t sent = sendControl(item.first, frame);]=] [=[int32_t sent = NI_OK;
            if (!NetGatewayDiscoveryProbe::observe(*this, item.first, frame, sent))
            {
                sent = sendControl(item.first, frame);
            }]=])

observe([=[return NetInterface::monotonicMilliseconds();]=] [=[return NetGatewayWireReceiver::clockMs();]=])

observe([=[return dial.m_port == endpoint.second && dial.m_address == endpoint.first;]=] [=[NetGatewayNodeWireTest::comparedCandidate();
        return dial.m_port == endpoint.second && dial.m_address == endpoint.first;]=])

observe([=[return peer.m_role == NI_LINK_NODE && !peer.m_closing &&]=] [=[NetGatewayNodeWireTest::comparedCandidate();
        return peer.m_role == NI_LINK_NODE && !peer.m_closing &&]=])

observe([=[for (auto item = m_members.begin(); item != m_members.end(); ++item)
        {]=] [=[for (auto item = m_members.begin(); item != m_members.end(); ++item)
        {
            NetGatewayNodeWireTest::visitedMemberRecord();]=])

observe([=[for (auto entry = m_retiredBoots.begin(); entry != m_retiredBoots.end();)
    {]=] [=[for (auto entry = m_retiredBoots.begin(); entry != m_retiredBoots.end();)
    {
        NetGatewayNodeWireTest::visitedMemberRecord();]=])

observe([=[for (auto member = m_members.begin(); member != m_members.end();)
    {]=] [=[for (auto member = m_members.begin(); member != m_members.end();)
    {
        NetGatewayNodeWireTest::visitedMemberRecord();]=])

observe([=[const auto candidate = m_candidates.find(m_expiryEndpoint);]=] [=[NetGatewayNodeWireTest::lookedUpExpiredCandidate();
            const auto candidate = m_candidates.find(m_expiryEndpoint);]=])

observe([=[NetGatewayNode::self() const
{]=] [=[NetGatewayNode::self() const
{
    NetGatewayDiscoveryProbe* probe = NetGatewayDiscoveryProbe::current(*this);
    if (probe && probe->m_endpoint) { return *probe->m_endpoint; }]=])

observe([=[if (!GatewayNodeDirectoryRecord(own, record))]=] [=[NetGatewayDiscoveryProbe* probe = NetGatewayDiscoveryProbe::current(*this);
    if (probe)
    {
        ++probe->m_snapshotEncodes;
        if (probe->m_failEncode) { return NI_NO_MEMORY; }
    }
    if (!GatewayNodeDirectoryRecord(own, record))]=])

observe([=[NetInterfaceDirectory::readSingleNode(message, record)]=] [=[NetGatewayDiscoveryProbe::readResult(*this, NetInterfaceDirectory::readSingleNode(message, record))]=])

observe([=[GatewayNodeParseDirectory(frame, points)]=] [=[NetGatewayDiscoveryProbe::readResult(*this, GatewayNodeParseDirectory(frame, points))]=])

observe([=[void NetGatewayNode::close(uint64_t peer, int32_t reason)
{]=] [=[void NetGatewayNode::close(uint64_t peer, int32_t reason)
{
    NetGatewayDiscoveryProbe* probe = NetGatewayDiscoveryProbe::current(*this);
    if (probe) { probe->m_closeReason = reason; }]=])

observe([=[const uint64_t routeId = channel->second;]=] [=[if (NetGatewayDiscoveryProbe* probe = NetGatewayDiscoveryProbe::current(*this)) { ++probe->m_disconnectVisits; }
            const uint64_t routeId = channel->second;]=])

observe([=[std::string bytes(size, '\0');]=] [=[if (NetGatewayDiscoveryProbe::takeFault(NetGatewayAllocationSerialize))
        {
            throw std::bad_alloc();
        }
        std::string bytes(size, '\0');]=])

observe([=[target->second.m_controls.push_back(record);]=] [=[if (NetGatewayDiscoveryProbe::takeFault(NetGatewayAllocationQueue))
        {
            throw std::bad_alloc();
        }
        target->second.m_controls.push_back(record);]=])

observe([=[if (!message.serializedSize(size))]=] [=[if (!message.serializedSize(size) || NetGatewayDiscoveryProbe::takeFault(NetGatewaySizeFailure))]=])

string(ASCII 239 187 191 bom)
string(REGEX REPLACE "^${bom}" "" source "${source}")
get_filename_component(directory "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${directory}")
file(WRITE "${OUTPUT}" "${bom}#include \"NetGatewayNodeWireTest.h\"\n${source}")