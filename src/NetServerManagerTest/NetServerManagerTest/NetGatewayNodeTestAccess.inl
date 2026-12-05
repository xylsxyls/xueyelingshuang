template<class Tag>
typename Tag::Type& NetNodeTestSlot<Tag>::value()
{
    static typename Tag::Type s_member = nullptr;
    return s_member;
}

/** 取得测试标签登记的实际成员
@param [in] tag 成员类型选择器
@return 生产类对应的成员指针
*/
template<class Tag>
typename Tag::Type netNodeTestMember(Tag tag)
{
    (void)tag;
    return NetNodeTestSlot<Tag>::value();
}

template<class Tag, typename Tag::Type Member>
const typename Tag::Type NetNodeTestMember<Tag, Member>::s_member = (NetNodeTestSlot<Tag>::value() = Member);

template struct NetNodeTestMember<NetNodeTestBoot, &NetGatewayNode::m_boot>;

template struct NetNodeTestMember<NetNodeTestCandidates, &NetGatewayNode::m_candidates>;

template struct NetNodeTestMember<NetNodeTestChannels, &NetGatewayNode::m_channels>;

template struct NetNodeTestMember<NetNodeTestLastOutbound, &NetGatewayNode::m_lastOutbound>;

template struct NetNodeTestMember<NetNodeTestLastRoute, &NetGatewayNode::m_lastRoute>;

template struct NetNodeTestMember<NetNodeTestMembers, &NetGatewayNode::m_members>;

template struct NetNodeTestMember<NetNodeTestMeshDirty, &NetGatewayNode::m_meshDirty>;

template struct NetNodeTestMember<NetNodeTestPeers, &NetGatewayNode::m_peers>;

template struct NetNodeTestMember<NetNodeTestPendingOpens, &NetGatewayNode::m_pendingOpens>;

template struct NetNodeTestMember<NetNodeTestRecordBytes, &NetGatewayNode::m_recordBytes>;

template struct NetNodeTestMember<NetNodeTestRoutes, &NetGatewayNode::m_routes>;

template struct NetNodeTestMember<NetNodeTestSnapshot, &NetGatewayNode::m_snapshot>;

template struct NetNodeTestMember<NetNodeTestSnapshotAt, &NetGatewayNode::m_snapshotAt>;

template struct NetNodeTestMember<NetNodeTestSnapshotRevision, &NetGatewayNode::m_snapshotRevision>;

template struct NetNodeTestMember<NetNodeTestSelect, &NetGatewayNode::select>;

template struct NetNodeTestMember<NetNodeTestOpen, &NetGatewayNode::open>;

template struct NetNodeTestMember<NetNodeTestFlushRecords, &NetGatewayNode::flushRecords>;

template struct NetNodeTestMember<NetNodeTestPollMesh, &NetGatewayNode::pollMesh>;

template struct NetNodeTestMember<NetNodeTestExpireMembers, &NetGatewayNode::expireMembers>;

template struct NetNodeTestMember<NetNodeTestRemember, &NetGatewayNode::remember>;

template struct NetNodeTestMember<NetNodeTestRetire, &NetGatewayNode::retire>;

template struct NetNodeTestMember<NetNodeTestQueueControl, &NetGatewayNode::queueControl>;

template struct NetNodeTestMember<NetNodeTestOnLinkClosed, &NetGatewayNode::onLinkClosed>;
template struct NetNodeTestMember<NetNodeTestOnLinkRecord, &NetGatewayNode::onLinkRecord>;

template struct NetNodeTestMember<NetNodeTestRecordPool, &NetGatewayNode::m_recordPool>;

template struct NetNodeTestMember<NetNodeTestRoutePool, &NetGatewayNode::m_routePool>;
template struct NetNodeTestMember<NetNodeTestLocalListener, &NetGatewayNode::m_localListener>;