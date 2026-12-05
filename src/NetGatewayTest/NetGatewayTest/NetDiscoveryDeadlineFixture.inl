// 仅测试持有成员地址，生产代码中不增加访问入口
template<class Tag>
typename Tag::Type& NetDiscoveryDeadlineSlot<Tag>::value()
{
    static typename Tag::Type s_member = nullptr;
    return s_member;
}

template<class Tag, class MemberType, MemberType Member>
const MemberType NetDiscoveryDeadlineAccess<Tag, MemberType, Member>::m_member = (NetDiscoveryDeadlineSlot<Tag>::value() = Member);

template<class Tag>
typename Tag::Type netDiscoveryDeadlineMember(Tag tag)
{
    (void)tag;
    if (NetDiscoveryDeadlineSlot<Tag>::value() == nullptr)
    {
        throw std::runtime_error("White-box test member was not registered");
    }
    return NetDiscoveryDeadlineSlot<Tag>::value();
}

template<class Subject>
NetDiscoveryDeadlineFixture<Subject>::NetDiscoveryDeadlineFixture(Subject& input, uint64_t totalDeadline) :
    m_subject(input), m_state(*(input.*netDiscoveryDeadlineMember(NetDiscoveryDeadlineStateTag<Subject>()))),
    m_deadline((std::min)(totalDeadline, NetDiscoveryDeadlineNow() + 5000)), m_controls(0), m_closes(0), m_reason(NI_READY)
{
}

template<class Subject>
NetDiscoveryDeadlineFixture<Subject>::~NetDiscoveryDeadlineFixture()
{
    m_subject.shutdown();
    bool reported = false;
    while (!m_subject.stopped())
    {
        if (!reported && NetDiscoveryDeadlineNow() >= m_deadline)
        {
            std::fprintf(stderr, "DISCOVERY_CLEANUP_AFTER_DEADLINE cache still owned\n");
            reported = true;
        }
        m_subject.poll(); std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    m_server.shutdown();
}

template<class Subject>
void NetDiscoveryDeadlineFixture<Subject>::checkTime() const
{
    NetDiscoveryDeadlineRequire(NetDiscoveryDeadlineNow() < m_deadline, "discovery deadline fixture exceeded five seconds");
}

template<class Subject>
void NetDiscoveryDeadlineFixture<Subject>::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    (m_subject.*netDiscoveryDeadlineMember(NetDiscoveryDeadlineReadyTag<Subject>()))(peer, identity);
}

template<class Subject>
bool NetDiscoveryDeadlineFixture<Subject>::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    ++m_controls; return (m_subject.*netDiscoveryDeadlineMember(NetDiscoveryDeadlineControlTag<Subject>()))(peer, frame);
}

template<class Subject>
bool NetDiscoveryDeadlineFixture<Subject>::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& frame)
{
    return (m_subject.*netDiscoveryDeadlineMember(NetDiscoveryDeadlineRecordTag<Subject>()))(peer, frame);
}

template<class Subject>
void NetDiscoveryDeadlineFixture<Subject>::onLinkClosed(uint64_t peer, int32_t value)
{
    ++m_closes; m_reason = value; (m_subject.*netDiscoveryDeadlineMember(NetDiscoveryDeadlineClosedTag<Subject>()))(peer, value);
}

template<class Subject>
void NetDiscoveryDeadlineFixture<Subject>::start(const NetInterfaceLinkOptions& node)
{
    NetDiscoveryDeadlineBindWire(m_server, m_serverWire);
    NetDiscoveryDeadlineRequire(m_server.listen("127.0.0.1", 9500, node, &m_listener) == NI_OK, "discovery node listen");
    std::vector<NetGatewayAddress> seeds(1);
    seeds[0].m_address = "127.0.0.1"; seeds[0].m_port = 9500;
    NetInterfaceTlsOptions tls = {}; tls.entropy = NetInterfaceTlsTestPair::strongRandom;
    NetDiscoveryDeadlineRequire(m_subject.start(seeds, m_file.m_path, tls) == NI_OK, "discovery start with real cache backend");
    NetDiscoveryDeadlineRequire(m_subject.choose(m_state.m_current), "discovery initial seed selection");
    // 只注入尚未启动的字节环境。ready/waiting/目录全部由真实链路和发现器产生。
    m_state.m_link.reset(new NetLinkTransport(m_state.m_config.m_transport));
    NetDiscoveryDeadlineBindWire(*m_state.m_link, m_clientWire);
    NetInterfaceLinkOptions client = {}; client.m_version = 3; client.m_role = NI_LINK_CLIENT; client.m_tls = tls;
    NetDiscoveryDeadlineRequire(m_state.m_link->connect("127.0.0.1", 9500, client, this, m_state.m_peer) == NI_OK, "discovery client connect");
    m_serverWire.m_connected(m_serverWire.m_observer, 1);
    m_clientWire.m_connected(m_clientWire.m_observer, 1);
}

template<class Subject>
void NetDiscoveryDeadlineFixture<Subject>::advance()
{
    checkTime(); NetDiscoveryDeadlineRequire(m_subject.poll(), "discovery stopped before completion"); m_server.poll();
    NetDiscoveryDeadlineTransfer(m_clientWire, m_serverWire); NetDiscoveryDeadlineTransfer(m_serverWire, m_clientWire);
    checkTime();
    NetDiscoveryDeadlineRequire(!m_listener.m_invalid, "discovery authenticated request fields");
}

template<class Subject>
void NetDiscoveryDeadlineFixture<Subject>::request(uint32_t count)
{
    while (m_listener.m_requests.size() < count) { advance(); }
    checkTime();
    NetDiscoveryDeadlineRequire(m_listener.m_ready == 1 && m_listener.m_requests.size() == count && m_listener.m_requests.back() == count,
        "discovery request sequence was not produced by real TLS");
}

template<class Subject>
void NetDiscoveryDeadlineFixture<Subject>::respond(const char* nodeName, uint32_t port)
{
    NetInterfaceDirectoryNodeData point = {};
    point.m_structSize = sizeof(point); point.m_version = 1;
    NetDiscoveryDeadlineRequire(std::strlen(nodeName) < sizeof(point.m_name), "discovery fixture node name bound");
    std::strcpy(point.m_name, nodeName); std::strcpy(point.m_address, "127.0.0.2");
    point.m_port = port; point.m_capacity = 7; point.m_boot = 9;
    NetDirectorySnapshot snapshot;
    NetDiscoveryDeadlineRequire(snapshot.create(&point, 1) == NI_OK, "discovery directory fixture");
    std::string cache;
    NetDiscoveryDeadlineRequire(snapshot.cache(1, cache) == NI_OK && cache.size() > 48, "discovery directory wire encoding");
    NetInterfaceFrame response = {};
    response.m_kind = NI_RESPONSE; response.m_messageType = NI_GATEWAY_DISCOVER;
    response.m_requestId = m_listener.m_requests.back();
    response.m_payload = reinterpret_cast<const uint8_t*>(cache.data()) + 16;
    response.m_payloadSize = static_cast<uint32_t>(cache.size() - 48);
    NetDiscoveryDeadlineRequire(m_server.sendControl(1, response) == NI_OK, "discovery response not accepted by real link");
}

template<class Subject>
void NetDiscoveryDeadlineFixture<Subject>::stop()
{
    m_subject.shutdown();
    while (!m_subject.stopped()) { checkTime(); m_subject.poll(); std::this_thread::yield(); }
    m_server.shutdown();
    NetDiscoveryDeadlineRequire(m_clientWire.m_destroys == 1, "discovery client host was not destroyed exactly once");
    m_file.remove();
    checkTime();
}

template<class Subject>
void NetDiscoveryDeadlineScenario(const NetInterfaceLinkOptions& node, int boundary,
    uint64_t* clock, uint64_t totalDeadline)
{
    NetGatewayDiscoveryConfig config;
    config.m_responseMs = 500; config.m_refreshMs = 60000; config.m_retryMs = 60000;
    config.m_cacheWriteMs = 60000; config.m_backoffMs = 0; config.m_jitterMs = 0;
    Subject subject(config);
    NetDiscoveryDeadlineFixture<Subject> fixture(subject, totalDeadline);
    fixture.start(node);
    fixture.request(1); fixture.respond(node.m_name, 8101);
    while (fixture.m_controls != 1) { fixture.advance(); }
    NetDiscoveryDeadlineRequire(subject.discovered() == 1 && fixture.m_state.m_nodes[0].m_port == 8101 && fixture.m_closes == 0,
        "discovery first authenticated directory failed");
    NetGatewayDirectoryStoreState& cache = NetDiscoveryDeadlineCacheState(fixture.m_state.m_cache);
    while (cache.m_phase != NET_CACHE_IDLE || !cache.m_pending.empty() || cache.m_lastWrite == 0)
    { fixture.advance(); std::this_thread::yield(); }
    const std::string saved = fixture.m_file.read();
    NetDiscoveryDeadlineRequire(saved.size() > 48 && saved.compare(0, 4, "NGC3") == 0, "discovery initial cache was not persisted");
    const uint64_t lastWrite = cache.m_lastWrite;
    const std::string pending = cache.m_pending, active = cache.m_active;
    if (clock) { *clock += config.m_refreshMs; }
    else { fixture.m_state.m_sentAt = NetDiscoveryDeadlineNow() - config.m_refreshMs; }
    fixture.request(2);
    // 排空首轮残留字节并恢复读，随后只推进服务器，保留第二条应答的完整密文。
    while (!fixture.m_serverWire.m_output.empty() || fixture.m_clientWire.m_paused) { fixture.advance(); }
    fixture.respond(node.m_name, 8102);
    while (fixture.m_serverWire.m_output.empty()) { fixture.checkTime(); fixture.m_server.poll(); }
    NetDiscoveryDeadlineRequire(fixture.m_serverWire.m_output.size() <= 16384, "discovery response exceeds one host delivery");
    if (clock)
    {
        const uint64_t expires = fixture.m_state.m_sentAt + config.m_responseMs;
        *clock = boundary < 0 ? expires - 1 : expires + static_cast<uint32_t>(boundary);
    }
    else
    {
        const uint64_t dispatchAt = fixture.m_state.m_sentAt + config.m_responseMs + 10;
        while (NetDiscoveryDeadlineNow() < dispatchAt)
        { fixture.checkTime(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    }
    // 不再调用advance：完整密文先排入输入，下一次发现poll必须先由TLS分派应答。
    fixture.m_clientWire.m_data(fixture.m_clientWire.m_observer, 1, fixture.m_serverWire.m_output.data(),
        static_cast<uint32_t>(fixture.m_serverWire.m_output.size()));
    fixture.m_serverWire.m_output.clear();
    fixture.checkTime(); NetDiscoveryDeadlineRequire(subject.poll(), "discovery deadline response poll"); fixture.checkTime();
    NetDiscoveryDeadlineRequire(fixture.m_controls == 2, "discovery boundary did not dispatch the captured TLS response");
    if (boundary < 0)
    {
        NetDiscoveryDeadlineRequire(subject.discovered() == 1 && fixture.m_state.m_nodes[0].m_port == 8102 && fixture.m_state.m_waiting == 0 &&
            fixture.m_closes == 0 && fixture.m_clientWire.m_closes == 0 && !cache.m_pending.empty() && cache.m_pending != pending,
            "discovery rejected an in-time authenticated response or failed to queue its cache");
    }
    else
    {
        NetDiscoveryDeadlineRequire(fixture.m_state.m_nodes.size() == 1 && fixture.m_state.m_nodes[0].m_port == 8101,
            "late discovery response replaced the old directory");
        while (fixture.m_closes == 0) { fixture.checkTime(); subject.poll(); }
        fixture.checkTime();
        NetDiscoveryDeadlineRequire(fixture.m_closes == 1 && fixture.m_reason == NI_TIMEOUT && fixture.m_clientWire.m_closes == 1 &&
            subject.discovered() == 1 && fixture.m_state.m_nodes.size() == 1 && fixture.m_state.m_nodes[0].m_port == 8101 &&
            fixture.m_state.m_nodes[0].m_capacity == 7 && fixture.m_state.m_nodes[0].m_boot == 9,
            "late discovery response replaced the old directory or did not close once with NI_TIMEOUT");
        NetDiscoveryDeadlineRequire(fixture.m_state.m_candidates.size() == 2 && fixture.m_state.m_candidates[0].m_point.m_port == 9500 &&
            fixture.m_state.m_candidates[1].m_point.m_port == 8101, "late discovery response changed route candidates");
        NetDiscoveryDeadlineRequire(cache.m_pending == pending && cache.m_active == active && cache.m_lastWrite == lastWrite &&
            fixture.m_file.read() == saved, "late discovery response changed or queued the cache");
        for (uint32_t index = 0; index < 4; ++index) { fixture.checkTime(); subject.poll(); }
        NetDiscoveryDeadlineRequire(fixture.m_closes == 1 && fixture.m_clientWire.m_closes == 1, "discovery timeout repeated close");
    }
    fixture.stop();
}