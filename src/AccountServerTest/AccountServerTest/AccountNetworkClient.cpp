#include "AccountNetworkClient.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>
#include <cstring>

AccountNetworkEvent::~AccountNetworkEvent()
{
    NetInterface::wipe(m_body.empty() ? nullptr : m_body.data(), static_cast<uint32_t>(m_body.size()));
}

AccountNetworkRequest::AccountNetworkRequest() :
m_id(0), m_generation(0), m_started(0), m_finished(0), m_operation(0),
m_transport(NI_RPC_FAILED), m_result(ACCOUNT_UNAVAILABLE), m_submission(NI_OK), m_prepared(false), m_done(false)
{
}

AccountNetworkRequest::~AccountNetworkRequest()
{
    NetInterface::wipe(m_response.empty() ? nullptr : m_response.data(), static_cast<uint32_t>(m_response.size()));
    NetInterface::wipe(m_body.empty() ? nullptr : m_body.data(), static_cast<uint32_t>(m_body.size()));
}

AccountNetworkMailbox::AccountNetworkMailbox() :
m_overflow(false)
{
}

AccountNetworkClient::AccountNetworkClient(const AccountNetworkFunctions& functions, bool pureC) :
m_functions(&functions), m_network(nullptr), m_c(nullptr), m_pureC(pureC), m_initialized(false), m_product(0),
m_generation(0), m_generationBase(0), m_ready(false), m_stopped(true), m_mailbox(new AccountNetworkMailbox)
{
}

AccountNetworkClient::~AccountNetworkClient()
{
    if (!close() && m_network != nullptr)
    {
        // 违规提供方尚可能访问回调；安全保留目标，测试必须失败，不能delete造成悬空回调
        m_mailbox.release();
    }
    accountClientDestroy(m_c);
}

uint64_t AccountNetworkClient::now()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

void AccountNetworkClient::fail(const char* message)
{
    if (m_error.empty())
    {
        m_error = message;
    }
}

bool AccountNetworkClient::connect(uint32_t product, uint32_t port, uint32_t desktopPid, uint8_t device, uint32_t platform)
{
    if (m_network != nullptr || !m_pending.empty() || (m_initialized && product != m_product) ||
        product < 100 || product > 103 || port == 0 || port > 65535 || device == 0 || platform < 1 || platform > 3)
    {
        fail("invalid test client configuration");
        return false;
    }
    m_product = product;
    const int32_t initialized = m_initialized ? ACCOUNT_OK : m_pureC ? accountClientCreate(product, &m_c) : m_cpp.init(product);
    if (initialized != ACCOUNT_OK)
    {
        fail("Account public initialization failed");
        return false;
    }
    m_initialized = true;
    m_generationBase = m_generation;
    NetInterfaceClientCallbacks callbacks = {};
    callbacks.structSize = sizeof(callbacks);
    callbacks.version = 1;
    callbacks.context = m_mailbox.get();
    callbacks.ready = onReady;
    callbacks.result = onResult;
    callbacks.frame = onFrame;
    callbacks.closed = onClosed;
    if (m_functions->create(&callbacks, &m_network) != NI_OK || m_network == nullptr)
    {
        fail("network client create failed");
        return false;
    }
    AccountSenderCallbacks sender = {};
    sender.structSize = sizeof(sender);
    sender.version = 1;
    sender.context = sender.preparedContext = this;
    sender.begin = senderBegin;
    sender.post = senderPost;
    sender.cancel = senderCancel;
    sender.prepared = senderPrepared;
    const int32_t bound = m_pureC ? accountClientBindSender(m_c, &sender) : m_cpp.bindSender(&sender);
    if (bound != NI_OK) { fail("Account sender binding failed"); return false; }
    if (m_functions->desktop != nullptr && (desktopPid == 0 ||
        m_functions->desktop(m_network, static_cast<int32_t>(desktopPid)) != NI_OK))
    {
        fail("owned desktop gateway configuration failed");
        return false;
    }
    NetInterfaceClientOptions options = {};
    options.structSize = sizeof(options);
    options.version = 1;
    options.address = "127.0.0.1";
    options.port = port;
    options.platform = platform;
    options.capabilities = 7;
    options.maxRequests = 16;
    options.maxChunk = 4096;
    options.handshakeTimeoutMs = 5000;
    options.tls.handshakeTimeoutMs = 5000;
    options.tls.entropy = CSystem::secureRandomBytesCallback;
    std::memset(options.device, device, sizeof(options.device));
    m_stopped = false;
    if (m_functions->connect(m_network, product, 0, &options) != NI_OK)
    {
        fail("network service connect rejected");
        return false;
    }
    return true;
}

bool AccountNetworkClient::capture(AccountNetworkMailbox* mailbox, uint32_t kind, uint64_t generation,
    uint64_t request, uint32_t product, uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    try
    {
        if (size > 8192 || (size != 0 && bytes == nullptr))
        {
            mailbox->m_overflow.store(true);
            return false;
        }
        std::lock_guard<std::mutex> lock(mailbox->m_mutex);
        if (mailbox->m_events.size() >= 256)
        {
            mailbox->m_overflow.store(true);
            return false;
        }
        AccountNetworkEvent event = {};
        event.m_kind = kind;
        event.m_generation = generation;
        event.m_request = request;
        event.m_product = product;
        event.m_operation = operation;
        event.m_status = status;
        event.m_reason = static_cast<int32_t>(status);
        if (size != 0)
        {
            event.m_body.assign(bytes, bytes + size);
        }
        mailbox->m_events.push_back(std::move(event));
        return true;
    }
    catch (...)
    {
        mailbox->m_overflow.store(true);
        return false;
    }
}

void AccountNetworkClient::onReady(void* context, uint64_t generation, uint32_t requests, uint32_t chunk)
{
    (void)requests;
    (void)chunk;
    capture(static_cast<AccountNetworkMailbox*>(context), 1, generation, 0, 0, 0, 0, nullptr, 0);
}

void AccountNetworkClient::onResult(void* context, uint64_t generation, uint64_t request, uint32_t product,
    uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    capture(static_cast<AccountNetworkMailbox*>(context), 2, generation, request, product, operation, status, bytes, size);
}

int32_t AccountNetworkClient::onFrame(void* context, uint64_t generation, const NetInterfaceFrame* frame)
{
    if (frame == nullptr || frame->m_kind != NI_EVENT || frame->m_messageType != ACCOUNT_EVENT_SESSION_REPLACED)
    {
        return 1;
    }
    return capture(static_cast<AccountNetworkMailbox*>(context), 3, generation, 0, frame->m_productId,
        frame->m_messageType, 0, frame->m_payload, frame->m_payloadSize) ? 1 : 0;
}

void AccountNetworkClient::onClosed(void* context, uint64_t generation, int32_t reason, int32_t detail)
{
    (void)detail;
    capture(static_cast<AccountNetworkMailbox*>(context), 4, generation, 0, 0, 0, static_cast<uint32_t>(reason), nullptr, 0);
}

bool AccountNetworkClient::pump()
{
    if (m_network == nullptr)
    {
        return m_error.empty();
    }
    const int32_t polled = m_functions->poll(m_network);
    if (polled == NI_OK)
    {
        m_stopped = true;
    }
    else if (polled < 0)
    {
        fail("network poll failed");
    }
    if (m_mailbox->m_overflow.load())
    {
        fail("callback mailbox overflow or invalid input");
    }
    std::deque<AccountNetworkEvent> events;
    {
        std::lock_guard<std::mutex> lock(m_mailbox->m_mutex);
        events.swap(m_mailbox->m_events);
    }
    for (AccountNetworkEvent& event : events)
    {
        if (event.m_generation == 0 || event.m_generation > UINT64_MAX - m_generationBase)
        {
            fail("invalid or overflowing rebuilt transport generation");
            continue;
        }
        event.m_generation += m_generationBase;
        if (event.m_kind == 1)
        {
            if (event.m_generation == 0 || event.m_generation <= m_generation)
            {
                fail("non-increasing network generation");
                continue;
            }
            m_generation = event.m_generation;
            m_ready = true;
            const int32_t result = m_pureC ? accountClientSetConnection(m_c, m_generation) : m_cpp.setConnection(m_generation);
            if (result != ACCOUNT_OK)
            {
                fail("Account rejected actual ready generation");
            }
        }
        else if (event.m_kind == 2)
        {
            const auto found = m_pending.find(event.m_request);
            if (found == m_pending.end())
            {
                fail("unknown or duplicate network terminal");
                continue;
            }
            const std::shared_ptr<AccountNetworkRequest> request = found->second;
            if (request->m_done || event.m_generation != request->m_generation || event.m_product != m_product ||
                event.m_operation != request->m_operation)
            {
                fail("network terminal identity mismatch");
                continue;
            }
            request->m_transport = event.m_status;
            request->m_response.swap(event.m_body);
            if (request->m_prepared && event.m_status == NI_RPC_SUCCESS)
            {
                request->m_result = m_pureC ? accountClientApplyResponse(m_c, event.m_generation, event.m_request,
                event.m_operation, event.m_status == NI_RPC_SUCCESS, request->m_response.empty() ? nullptr : request->m_response.data(),
                static_cast<uint32_t>(request->m_response.size())) : m_cpp.applyResponse(event.m_generation, event.m_request,
                event.m_operation, event.m_status == NI_RPC_SUCCESS, request->m_response.empty() ? nullptr : request->m_response.data(),
                    static_cast<uint32_t>(request->m_response.size()));
            }
            else
            {
                if (request->m_prepared)
                {
                    if (m_pureC) { accountClientCancel(m_c, event.m_request); }
                    else { m_cpp.cancel(event.m_request); }
                }
                request->m_result = request->m_submission == NI_LIMIT_EXCEEDED || event.m_status == NI_RPC_BUSY ? ACCOUNT_BUSY :
                    !request->m_prepared ? ACCOUNT_INVALID : event.m_status == NI_RPC_CANCELLED ? ACCOUNT_CANCELLED : ACCOUNT_UNAVAILABLE;
            }
            request->m_finished = now();
            request->m_done = true;
            m_pending.erase(found);
        }
        else if (event.m_kind == 3 && event.m_generation == m_generation && event.m_product == m_product)
        {
            if (m_pureC)
            {
                accountClientApplyEvent(m_c, event.m_generation, event.m_body.data(), static_cast<uint32_t>(event.m_body.size()));
            }
            else
            {
                m_cpp.applyEvent(event.m_generation, event.m_body.data(), static_cast<uint32_t>(event.m_body.size()));
            }
        }
        else if (event.m_kind == 4 && event.m_generation == m_generation)
        {
            m_ready = false;
            if (m_pureC)
            {
                accountClientSetConnection(m_c, 0);
            }
            else
            {
                m_cpp.setConnection(0);
            }
            if (!m_pending.empty())
            {
                fail("connection closed before request terminals");
            }
        }
    }
    return m_error.empty();
}

std::shared_ptr<AccountNetworkRequest> AccountNetworkClient::request(uint32_t operation,
    const std::vector<uint8_t>& parameters, uint32_t timeoutMs, bool synchronous)
{
    if (synchronous)
    {
        const auto request = prepare(operation, parameters, timeoutMs);
        if (!request->m_done && request->m_prepared) { submit(request, true); }
        return request;
    }
    std::shared_ptr<AccountNetworkRequest> request(new AccountNetworkRequest);
    request->m_started = now();
    request->m_operation = operation;
    request->m_generation = m_generation;
    m_starting = request;
    uint64_t id = 0;
    const uint8_t* bytes = parameters.empty() ? nullptr : parameters.data();
    request->m_submission = m_pureC ? accountClientRequest(m_c, operation, bytes, static_cast<uint32_t>(parameters.size()), timeoutMs, &id) :
        m_cpp.request(operation, bytes, static_cast<uint32_t>(parameters.size()), timeoutMs, &id);
    request->m_prepared = request->m_submission == NI_OK;
    m_starting.reset();
    if (id == 0)
    {
        request->m_done = true;
        request->m_finished = now();
        request->m_result = request->m_submission == NI_LIMIT_EXCEEDED ? ACCOUNT_BUSY : ACCOUNT_UNAVAILABLE;
    }
    return request;
}

int32_t AccountNetworkClient::senderBegin(void* context, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t* id)
{
    AccountNetworkClient* owner = static_cast<AccountNetworkClient*>(context);
    return owner->m_functions->begin(owner->m_network, product, operation, timeout, id);
}

int32_t AccountNetworkClient::senderPost(void* context, uint64_t id, const uint8_t* bytes, uint32_t size)
{
    AccountNetworkClient* owner = static_cast<AccountNetworkClient*>(context);
    return owner->m_functions->post(owner->m_network, id, bytes, size);
}

int32_t AccountNetworkClient::senderCancel(void* context, uint64_t id)
{
    AccountNetworkClient* owner = static_cast<AccountNetworkClient*>(context);
    return owner->m_functions->cancel(owner->m_network, id);
}

int32_t AccountNetworkClient::senderPrepared(void* context, uint64_t id, uint32_t operation)
{
    AccountNetworkClient* owner = static_cast<AccountNetworkClient*>(context);
    if (!owner->m_starting || owner->m_starting->m_operation != operation || owner->m_pending.count(id)) { return NI_INVALID_STATE; }
    owner->m_starting->m_id = id;
    owner->m_pending.emplace(id, owner->m_starting);
    return NI_OK;
}

std::shared_ptr<AccountNetworkRequest> AccountNetworkClient::prepare(uint32_t operation,
    const std::vector<uint8_t>& parameters, uint32_t timeoutMs)
{
    std::shared_ptr<AccountNetworkRequest> request(new AccountNetworkRequest);
    request->m_started = now();
    request->m_operation = operation;
    request->m_generation = m_generation;
    uint64_t id = 0;
    const int32_t begun = m_functions->begin(m_network, m_product, operation, timeoutMs, &id);
    if (begun != NI_OK)
    {
        request->m_finished = now();
        request->m_done = true;
        request->m_result = begun == NI_LIMIT_EXCEEDED ? ACCOUNT_BUSY : ACCOUNT_UNAVAILABLE;
        request->m_submission = begun;
        return request;
    }
    request->m_id = id;
    m_pending.emplace(id, request);
    uint8_t body[8192];
    uint32_t size = 0;
    const int32_t built = m_pureC ? accountClientBuildRequest(m_c, operation, id,
        parameters.empty() ? nullptr : parameters.data(), static_cast<uint32_t>(parameters.size()), body, sizeof(body), &size) :
        m_cpp.buildRequest(operation, id, parameters.empty() ? nullptr : parameters.data(),
            static_cast<uint32_t>(parameters.size()), body, sizeof(body), &size);
    request->m_prepared = built == NI_OK;
    if (built == NI_OK)
    {
        request->m_body.assign(body, body + size);
    }
    NetInterface::wipe(body, sizeof(body));
    request->m_submission = built;
    if (built != NI_OK)
    {
        // 失败不能重放可能已经交付的写操作；仍等待网络唯一终态
        m_functions->cancel(m_network, id);
    }
    return request;
}

int32_t AccountNetworkClient::submit(const std::shared_ptr<AccountNetworkRequest>& request, bool synchronous)
{
    if (!request || request->m_done || !request->m_prepared || request->m_body.empty() ||
        m_pending.find(request->m_id) == m_pending.end()) { return NI_INVALID_STATE; }
    request->m_submission = synchronous ? m_functions->send(m_network, request->m_id, request->m_body.data(),
        static_cast<uint32_t>(request->m_body.size())) : m_functions->post(m_network, request->m_id,
        request->m_body.data(), static_cast<uint32_t>(request->m_body.size()));
    NetInterface::wipe(request->m_body.data(), static_cast<uint32_t>(request->m_body.size()));
    request->m_body.clear();
    if (request->m_submission != NI_OK) { m_functions->cancel(m_network, request->m_id); }
    return request->m_submission;
}

int32_t AccountNetworkClient::cancel(uint64_t request)
{
    return m_functions->cancel(m_network, request);
}

bool AccountNetworkClient::close()
{
    if (m_network == nullptr)
    {
        return true;
    }
    m_functions->close(m_network, 0);
    const uint64_t deadline = now() + 5000;
    while (!m_stopped && now() < deadline)
    {
        pump();
        if (!m_stopped)
        {
            CSystem::sleepPrecise(1);
        }
    }
    if (!m_stopped || m_functions->destroy(m_network) != NI_OK)
    {
        fail("network close/destroy did not converge");
        return false;
    }
    m_network = nullptr;
    m_ready = false;
    return true;
}

std::vector<uint8_t> AccountNetworkClient::state()
{
    std::vector<uint8_t> value(8192);
    uint32_t size = 0;
    const int32_t result = m_pureC ? accountClientCopyState(m_c, value.data(), static_cast<uint32_t>(value.size()), &size) :
        m_cpp.copyState(value.data(), static_cast<uint32_t>(value.size()), &size);
    if (result != NI_OK)
    {
        fail("Account public state copy failed");
        value.clear();
    }
    else
    {
        value.resize(size);
    }
    return value;
}

bool AccountNetworkClient::ready() const
{
    return m_ready && m_error.empty();
}

size_t AccountNetworkClient::pending() const
{
    return m_pending.size();
}

const std::string& AccountNetworkClient::error() const
{
    return m_error;
}