#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "NetDiscoveryDeadlineFixture.h"

template struct NetDiscoveryDeadlineAccess<NetDiscoveryDeadlineLinkTag, NetDiscoveryDeadlineLinkMember, &NetLinkTransport::m_state>;
template struct NetDiscoveryDeadlineAccess<NetDiscoveryDeadlineRelayTag, NetDiscoveryDeadlineRelayMember, &NetRelayTransport::m_state>;
template struct NetDiscoveryDeadlineAccess<NetDiscoveryDeadlineHostTag, NetDiscoveryDeadlineHostMember, &NetHostSocket::m_state>;
template struct NetDiscoveryDeadlineAccess<NetDiscoveryDeadlineCacheTag, NetDiscoveryDeadlineCacheMember, &NetGatewayDirectoryStore::m_state>;

void NetDiscoveryDeadlineRequire(bool condition, const char* message)
{
    if (!condition) { throw std::runtime_error(message); }
}

uint64_t NetDiscoveryDeadlineNow()
{
    return NetInterface::monotonicMilliseconds();
}

NetDiscoveryDeadlineWire::NetDiscoveryDeadlineWire() :
    m_observer(nullptr), m_connected(nullptr), m_data(nullptr), m_writable(nullptr), m_closed(nullptr),
    m_live(false), m_paused(false), m_closes(0), m_destroys(0)
{
}

int32_t NetDiscoveryDeadlineWire::create(void* context, void* observer, NetHostConnected connected, NetHostData data,
    NetHostWritable writable, NetHostClosed closed, void** instance)
{
    NetDiscoveryDeadlineWire& wire = *static_cast<NetDiscoveryDeadlineWire*>(context);
    wire.m_observer = observer; wire.m_connected = connected; wire.m_data = data;
    wire.m_writable = writable; wire.m_closed = closed; *instance = &wire;
    return 0;
}

int32_t NetDiscoveryDeadlineWire::listen(void* instance, const char*, uint32_t, uint32_t)
{
    static_cast<NetDiscoveryDeadlineWire*>(instance)->m_live = true; return 0;
}

int32_t NetDiscoveryDeadlineWire::connect(void* instance, const char*, uint32_t, uint64_t* peer)
{
    static_cast<NetDiscoveryDeadlineWire*>(instance)->m_live = true; *peer = 1; return 0;
}

int32_t NetDiscoveryDeadlineWire::poll(void* instance)
{
    return static_cast<NetDiscoveryDeadlineWire*>(instance)->m_live ? 1 : 0;
}

int32_t NetDiscoveryDeadlineWire::write(void* instance, uint64_t, const uint8_t* bytes, uint32_t size)
{
    NetDiscoveryDeadlineWire& wire = *static_cast<NetDiscoveryDeadlineWire*>(instance);
    if (!wire.m_live) { return -1; }
    if (size) { wire.m_output.insert(wire.m_output.end(), bytes, bytes + size); }
    return 0;
}

int32_t NetDiscoveryDeadlineWire::pause(void* instance, uint64_t, int32_t paused)
{
    static_cast<NetDiscoveryDeadlineWire*>(instance)->m_paused = paused != 0; return 0;
}

int32_t NetDiscoveryDeadlineWire::close(void* instance, uint64_t peer, int32_t reason)
{
    NetDiscoveryDeadlineWire& wire = *static_cast<NetDiscoveryDeadlineWire*>(instance);
    ++wire.m_closes;
    if (wire.m_live) { wire.m_live = false; wire.m_closed(wire.m_observer, peer, reason); }
    return 0;
}

int32_t NetDiscoveryDeadlineWire::shutdown(void* instance)
{
    NetDiscoveryDeadlineWire& wire = *static_cast<NetDiscoveryDeadlineWire*>(instance);
    if (wire.m_live) { return close(instance, 1, 0); }
    return 0;
}

int32_t NetDiscoveryDeadlineWire::destroy(void* instance)
{
    ++static_cast<NetDiscoveryDeadlineWire*>(instance)->m_destroys; return 0;
}

uint32_t NetDiscoveryDeadlineWire::port(void*)
{
    return 9500;
}

uint32_t NetDiscoveryDeadlineWire::peers(void* instance)
{
    return static_cast<NetDiscoveryDeadlineWire*>(instance)->m_live ? 1 : 0;
}

NetHostFunctions NetDiscoveryDeadlineWire::functions()
{
    NetHostFunctions result = {};
    result.structSize = sizeof(result); result.version = 1; result.context = this;
    result.create = create; result.listen = listen; result.connect = connect; result.poll = poll;
    result.write = write; result.pauseRead = pause; result.close = close; result.shutdown = shutdown;
    result.destroy = destroy; result.localPort = port; result.peerCount = peers;
    result.entropy = NetInterfaceTlsTestPair::strongRandom;
    return result;
}

void NetDiscoveryDeadlineTransfer(NetDiscoveryDeadlineWire& from, NetDiscoveryDeadlineWire& to)
{
    if (to.m_live && !to.m_paused && !from.m_output.empty())
    {
        const uint32_t count = static_cast<uint32_t>((std::min)(from.m_output.size(), size_t(1024)));
        to.m_data(to.m_observer, 1, from.m_output.data(), count);
        from.m_output.erase(from.m_output.begin(), from.m_output.begin() + count);
    }
}

NetDiscoveryDeadlineServerListener::NetDiscoveryDeadlineServerListener() : m_ready(0), m_invalid(false)
{
}

void NetDiscoveryDeadlineServerListener::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    ++m_ready; m_invalid = m_invalid || peer != 1 || identity.m_role != NI_LINK_CLIENT;
}

bool NetDiscoveryDeadlineServerListener::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    m_invalid = m_invalid || peer != 1 || frame.m_kind != NI_REQUEST || frame.m_productId != 0 ||
        frame.m_messageType != NI_GATEWAY_DISCOVER || frame.m_payloadSize != 0 || frame.m_requestId == 0;
    m_requests.push_back(frame.m_requestId);
    return true;
}

bool NetDiscoveryDeadlineServerListener::onLinkRecord(uint64_t, const NetInterfaceTunnelRecord&)
{
    m_invalid = true; return true;
}

void NetDiscoveryDeadlineServerListener::onLinkClosed(uint64_t, int32_t)
{
}

NetDiscoveryDeadlineReadHandle::NetDiscoveryDeadlineReadHandle(intptr_t value) : m_value(value)
{
}

NetDiscoveryDeadlineReadHandle::~NetDiscoveryDeadlineReadHandle()
{
    if (!CSystem::closeFileHandle(&m_value))
    { std::fprintf(stderr, "DISCOVERY_CACHE_READ_CLOSE_FAILED\n"); }
}

NetDiscoveryDeadlineCacheFile::NetDiscoveryDeadlineCacheFile() : m_owned(false)
{
    uint8_t random[16];
    NetDiscoveryDeadlineRequire(NetInterfaceTlsTestPair::strongRandom(nullptr, random, sizeof(random)) == 0, "discovery cache entropy");
#ifdef _WIN32
    std::vector<wchar_t> directory(32768);
    const DWORD length = GetTempPathW(static_cast<DWORD>(directory.size()), directory.data());
    NetDiscoveryDeadlineRequire(length > 0 && length < directory.size(), "discovery UTF16 temporary directory");
    m_path = CStringManager::UnicodeToUtf8(std::wstring(directory.data(), length));
    NetDiscoveryDeadlineRequire(!m_path.empty(), "discovery UTF8 temporary directory conversion");
#else
    const char* directory = std::getenv("TMPDIR");
    m_path = directory && *directory ? directory : "/tmp";
#endif
    if (m_path.back() != '/' && m_path.back() != '\\') { m_path += '/'; }
    m_path += "NetDiscoveryDeadline-";
    const char hex[] = "0123456789abcdef";
    for (uint8_t value : random) { m_path += hex[value >> 4]; m_path += hex[value & 15]; }
    m_path += ".ngc";
    intptr_t file = CSystem::openFileHandle(m_path.c_str(), NET_FILE_IO_OPEN_NEW);
    NetDiscoveryDeadlineRequire(file != -1, "discovery exclusive cache creation");
    m_owned = true;
    if (!CSystem::closeFileHandle(&file))
    {
        if (!CSystem::deleteFile(m_path.c_str()))
        { std::fprintf(stderr, "DISCOVERY_CACHE_CREATION_CLEANUP_FAILED\n"); }
        m_owned = false;
        throw std::runtime_error("discovery cache creation close");
    }
}

NetDiscoveryDeadlineCacheFile::~NetDiscoveryDeadlineCacheFile()
{
    if (m_owned && !CSystem::deleteFile(m_path.c_str()))
    { std::fprintf(stderr, "DISCOVERY_CACHE_DELETE_FAILED\n"); }
}

void NetDiscoveryDeadlineCacheFile::remove()
{
    NetDiscoveryDeadlineRequire(!m_owned || CSystem::deleteFile(m_path.c_str()), "discovery owned cache deletion");
    m_owned = false;
}

std::string NetDiscoveryDeadlineCacheFile::read() const
{
    NetDiscoveryDeadlineReadHandle file(CSystem::openFileHandle(m_path.c_str(), NET_FILE_IO_OPEN_READ));
    NetDiscoveryDeadlineRequire(file.m_value != -1, "discovery UTF8 cache read open");
    uint64_t size = 0;
    NetDiscoveryDeadlineRequire(CSystem::fileHandleSize(file.m_value, &size) && size > 48 && size <= NET_INTERFACE_DIRECTORY_BYTES + 48,
        "discovery cache read length");
    std::string bytes(static_cast<size_t>(size), '\0');
    uint32_t offset = 0;
    while (offset < bytes.size())
    {
        uint32_t received = 0;
        NetDiscoveryDeadlineRequire(CSystem::readFileHandle(file.m_value, offset, reinterpret_cast<uint8_t*>(&bytes[offset]),
            static_cast<uint32_t>(bytes.size()) - offset, &received) && received > 0 && received <= bytes.size() - offset,
            "discovery cache read content");
        offset += received;
    }
    NetDiscoveryDeadlineRequire(CSystem::closeFileHandle(&file.m_value), "discovery cache read close");
    return bytes;
}

void NetDiscoveryDeadlineBindWire(NetLinkTransport& link, NetDiscoveryDeadlineWire& wire)
{
    NetLinkTransportState& managed = *(link.*netDiscoveryDeadlineMember(NetDiscoveryDeadlineLinkTag()));
    NetRelayTransportState& relay = *(managed.m_raw.*netDiscoveryDeadlineMember(NetDiscoveryDeadlineRelayTag()));
    NetHostSocketState& socket = *(relay.m_channel.*netDiscoveryDeadlineMember(NetDiscoveryDeadlineHostTag()));
    NetDiscoveryDeadlineRequire(socket.m_phase == NET_HOST_IDLE && !socket.m_instance, "discovery wire injection after start");
    socket.m_functions = wire.functions();
}

NetGatewayDirectoryStoreState& NetDiscoveryDeadlineCacheState(NetGatewayDirectoryStore& cache)
{
    return *(cache.*netDiscoveryDeadlineMember(NetDiscoveryDeadlineCacheTag()));
}
#endif