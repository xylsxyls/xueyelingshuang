#include "Account.h"
#include "AccountClientState.h"

Account::Account() :
m_state(nullptr)
{
}

Account::~Account()
{
    uninit();
}

int32_t Account::init(uint32_t product)
{
    if (m_state != nullptr)
    {
        return ACCOUNT_CONFLICT;
    }
    if (product == 0 || product > INT32_MAX)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        m_state = new AccountClientState(product);
        return ACCOUNT_OK;
    }
    catch (...)
    {
        return ACCOUNT_UNAVAILABLE;
    }
}

void Account::uninit()
{
    delete m_state;
    m_state = nullptr;
}

int32_t Account::setConnection(uint64_t generation)
{
    return m_state != nullptr ? m_state->setConnection(generation) : ACCOUNT_INVALID;
}

int32_t Account::bindSender(const AccountSenderCallbacks* callbacks)
{
    return m_state != nullptr ? m_state->bindSender(callbacks) : NI_INVALID_ARGUMENT;
}

int32_t Account::request(uint32_t operation, const uint8_t* parameters, uint32_t size, uint32_t timeoutMs, uint64_t* requestId)
{
    if (requestId != nullptr)
    {
        *requestId = 0;
    }
    if (m_state == nullptr || requestId == nullptr || (parameters == nullptr && size != 0) || size > 8192 ||
        timeoutMs == 0 || timeoutMs > 60000)
    {
        return NI_INVALID_ARGUMENT;
    }
    return m_state->request(operation, parameters, size, timeoutMs, requestId);
}

int32_t Account::buildRequest(uint32_t operation, uint64_t requestId, const uint8_t* parameters, uint32_t size, uint8_t* output,
                              uint32_t capacity, uint32_t* required)
{
    if (required != nullptr)
    {
        *required = 0;
    }
    if (m_state == nullptr || required == nullptr || (output == nullptr && capacity != 0) || (parameters == nullptr && size != 0) ||
        size > 8192)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        return m_state->build(operation, requestId, parameters, size, output, capacity, required);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t Account::applyResponse(uint64_t generation, uint64_t requestId, uint32_t operation, bool transportOk, const uint8_t* response,
                               uint32_t size)
{
    if (m_state == nullptr || (response == nullptr && size != 0) || size > 8192)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return m_state->apply(generation, requestId, operation, transportOk, response, size);
    }
    catch (...)
    {
        m_state->setConnection(0);
        return ACCOUNT_UNAVAILABLE;
    }
}

int32_t Account::cancel(uint64_t requestId)
{
    return m_state != nullptr ? m_state->cancel(requestId) : ACCOUNT_INVALID;
}

int32_t Account::copyState(uint8_t* output, uint32_t capacity, uint32_t* required)
{
    if (required != nullptr)
    {
        *required = 0;
    }
    if (m_state == nullptr || required == nullptr || (output == nullptr && capacity != 0))
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        return m_state->copyState(output, capacity, required);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t Account::copyResponse(uint8_t* output, uint32_t capacity, uint32_t* required)
{
    if (required)
    {
        *required = 0;
    }
    if (!m_state || !required || (!output && capacity))
    {
        return NI_INVALID_ARGUMENT;
    }
    return m_state->copyResponse(output, capacity, required);
}


int32_t Account::buildAuthorization(const uint8_t* parameters, uint32_t size, uint8_t* output, uint32_t capacity, uint32_t* required)
{
    if (required)
    {
        *required = 0;
    }
    if (!m_state || !required || (!parameters && size) || size > 8192 || (!output && capacity))
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        return m_state->authorization(parameters, size, output, capacity, required);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t Account::applyEvent(uint64_t generation, const uint8_t* bytes, uint32_t size)
{
    if (!m_state || (!bytes && size) || size > 8192)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return m_state->event(generation, bytes, size);
    }
    catch (...)
    {
        m_state->setConnection(0);
        return ACCOUNT_UNAVAILABLE;
    }
}