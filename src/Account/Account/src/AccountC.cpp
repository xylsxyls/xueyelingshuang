#include "AccountC.h"
#include "Account.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <memory>
#include "CorrespondParam/CorrespondParamAPI.h"

#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif

int32_t accountClientCreate(uint32_t product, AccountClientHandle* handle)
{
    if (handle == nullptr)
    {
        return ACCOUNT_INVALID;
    }
    *handle = nullptr;
    if (product == 0 || product > INT32_MAX)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        std::unique_ptr<Account> client(new Account);
        const int32_t result = client->init(product);
        if (result == ACCOUNT_OK)
        {
            *handle = reinterpret_cast<AccountClientHandle>(client.release());
        }
        return result;
    }
    catch (...)
    {
        return ACCOUNT_UNAVAILABLE;
    }
}

void accountClientDestroy(AccountClientHandle handle)
{
    delete reinterpret_cast<Account*>(handle);
}

int32_t accountClientSetConnection(AccountClientHandle handle, uint64_t generation)
{
    return handle != nullptr ? reinterpret_cast<Account*>(handle)->setConnection(generation) : ACCOUNT_INVALID;
}

int32_t accountClientBindSender(AccountClientHandle handle, const AccountSenderCallbacks* callbacks)
{
    return handle != nullptr ? reinterpret_cast<Account*>(handle)->bindSender(callbacks) : NI_INVALID_ARGUMENT;
}

int32_t accountClientRequest(AccountClientHandle handle, uint32_t operation, const uint8_t* parameters,
    uint32_t size, uint32_t timeoutMs, uint64_t* requestId)
{
    if (requestId != nullptr)
    {
        *requestId = 0;
    }
    if (handle == nullptr || requestId == nullptr || (parameters == nullptr && size != 0) || size > 8192 ||
        timeoutMs == 0 || timeoutMs > 60000)
    {
        return NI_INVALID_ARGUMENT;
    }
    return reinterpret_cast<Account*>(handle)->request(operation, parameters, size, timeoutMs, requestId);
}

int32_t accountClientBuildRequest(AccountClientHandle handle, uint32_t operation, uint64_t requestId, const uint8_t* parameters,
                                  uint32_t size, uint8_t* output, uint32_t capacity, uint32_t* required)
{
    if (required != nullptr)
    {
        *required = 0;
    }
    if (handle == nullptr || required == nullptr || (output == nullptr && capacity != 0) || (parameters == nullptr && size != 0) ||
        size > 8192)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        return reinterpret_cast<Account*>(handle)->buildRequest(operation, requestId, parameters, size, output, capacity, required);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t accountClientApplyResponse(AccountClientHandle handle, uint64_t generation, uint64_t requestId, uint32_t operation,
                                   int32_t transportOk, const uint8_t* response, uint32_t size)
{
    if (handle == nullptr || (response == nullptr && size != 0) || size > 8192 || (transportOk != 0 && transportOk != 1))
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return reinterpret_cast<Account*>(handle)->applyResponse(generation, requestId, operation, transportOk != 0, response, size);
    }
    catch (...)
    {
        reinterpret_cast<Account*>(handle)->setConnection(0);
        return ACCOUNT_UNAVAILABLE;
    }
}

int32_t accountClientCancel(AccountClientHandle handle, uint64_t requestId)
{
    return handle != nullptr ? reinterpret_cast<Account*>(handle)->cancel(requestId) : ACCOUNT_INVALID;
}

int32_t accountClientCopyState(AccountClientHandle handle, uint8_t* output, uint32_t capacity, uint32_t* required)
{
    if (required != nullptr)
    {
        *required = 0;
    }
    if (handle == nullptr || required == nullptr || (output == nullptr && capacity != 0))
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        return reinterpret_cast<Account*>(handle)->copyState(output, capacity, required);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

const char* accountResultText(int32_t result)
{
    return accountProtocolResultText(result);
}

int32_t accountClientBuildAuthorization(AccountClientHandle handle, const uint8_t* parameters, uint32_t size, uint8_t* output,
                                        uint32_t capacity, uint32_t* required)
{
    if (required)
    {
        *required = 0;
    }
    if (!handle || !required || (!parameters && size) || size > 8192 || (!output && capacity))
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        return reinterpret_cast<Account*>(handle)->buildAuthorization(parameters, size, output, capacity, required);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t accountClientCopyResponse(AccountClientHandle handle, uint8_t* output, uint32_t capacity, uint32_t* required)
{
    if (required)
    {
        *required = 0;
    }
    if (!handle || !required || (!output && capacity))
    {
        return NI_INVALID_ARGUMENT;
    }
    return reinterpret_cast<Account*>(handle)->copyResponse(output, capacity, required);
}

int32_t accountClientApplyEvent(AccountClientHandle handle, uint64_t generation, const uint8_t* bytes, uint32_t size)
{
    if (!handle || (!bytes && size) || size > 8192)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return reinterpret_cast<Account*>(handle)->applyEvent(generation, bytes, size);
    }
    catch (...)
    {
        reinterpret_cast<Account*>(handle)->setConnection(0);
        return ACCOUNT_UNAVAILABLE;
    }
}