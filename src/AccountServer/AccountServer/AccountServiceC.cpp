#include "AccountService.h"
#include <cstring>
#include <memory>

int32_t accountServiceOpen(const uint8_t* path, uint32_t pathSize, int32_t mathEnabled, AccountServiceHandle* handle)
{
    if (handle == nullptr)
    {
        return ACCOUNT_INVALID;
    }
    *handle = nullptr;
    if (path == nullptr || pathSize == 0 || pathSize > 4096 || (mathEnabled != 0 && mathEnabled != 1))
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        std::unique_ptr<AccountService> service(
            new AccountService(std::string(reinterpret_cast<const char*>(path), pathSize), mathEnabled != 0));
        const int32_t result = service->status();
        if (result == ACCOUNT_OK)
        {
            *handle = reinterpret_cast<AccountServiceHandle>(service.release());
        }
        return result;
    }
    catch (...)
    {
        return ACCOUNT_UNAVAILABLE;
    }
}

void accountServiceClose(AccountServiceHandle handle)
{
    delete reinterpret_cast<AccountService*>(handle);
}

int32_t accountServiceExecute(AccountServiceHandle handle, uint32_t operation, const AccountOrigin* origin, const uint8_t* input,
                              uint32_t size)
{
    return accountServiceExecuteCancellable(handle, operation, origin, input, size, nullptr, nullptr);
}

int32_t accountServiceExecuteCancellable(AccountServiceHandle handle, uint32_t operation, const AccountOrigin* origin, const uint8_t* input,
                                         uint32_t size, AccountCancellation cancellation, void* context)
{
    if (handle != nullptr)
    {
        reinterpret_cast<AccountService*>(handle)->resetResponse();
    }
    if (handle == nullptr || origin == nullptr || (input == nullptr && size != 0) || size > 8192)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return reinterpret_cast<AccountService*>(handle)->execute(operation, *origin, input, size, cancellation, context);
    }
    catch (...)
    {
        // 输出编码/复制可能在SQL提交后失败；撤权效果仍须由宿主取走。
        reinterpret_cast<AccountService*>(handle)->discardResponse();
        return ACCOUNT_UNAVAILABLE;
    }
}

int32_t accountServiceCopyResponse(AccountServiceHandle handle, uint8_t* output, uint32_t capacity, uint32_t* required)
{
    if (required != nullptr)
    {
        *required = 0;
    }
    if (handle == nullptr || required == nullptr || (output == nullptr && capacity != 0))
    {
        return NI_INVALID_ARGUMENT;
    }
    const std::vector<uint8_t>& response = reinterpret_cast<AccountService*>(handle)->response();
    *required = static_cast<uint32_t>(response.size());
    if (response.empty())
    {
        return NI_NOT_FOUND;
    }
    if (capacity < response.size())
    {
        return NI_BUFFER_TOO_SMALL;
    }
    std::memcpy(output, response.data(), response.size());
    return NI_OK;
}

int32_t accountServiceCopyEffect(AccountServiceHandle handle, AccountServiceEffect* effect)
{
    if (!effect)
    {
        return ACCOUNT_INVALID;
    }
    std::memset(effect, 0, sizeof(*effect));
    return handle ? reinterpret_cast<AccountService*>(handle)->copyEffect(*effect) : ACCOUNT_INVALID;
}

int32_t accountServiceSetProviders(AccountServiceHandle handle, const AccountProviderOptions* options)
{
    if (!handle ||
        (options && (options->structSize != sizeof(AccountProviderOptions) || options->version != 1 || options->wechatEnabled > 1 ||
                     options->qqEnabled > 1 || ((options->wechatEnabled || options->qqEnabled) && !options->verifyExternal))))
    {
        return ACCOUNT_INVALID;
    }
    reinterpret_cast<AccountService*>(handle)->setProviders(options);
    return ACCOUNT_OK;
}

int32_t accountServiceCreateWorker(AccountServiceHandle owner, AccountServiceHandle* handle)
{
    if (handle == nullptr)
    {
        return ACCOUNT_INVALID;
    }
    *handle = nullptr;
    if (owner == nullptr)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        std::unique_ptr<AccountService> worker(reinterpret_cast<AccountService*>(owner)->createWorker());
        const int32_t result = worker->status();
        if (result == ACCOUNT_OK)
        {
            *handle = reinterpret_cast<AccountServiceHandle>(worker.release());
        }
        return result;
    }
    catch (...)
    {
        return ACCOUNT_UNAVAILABLE;
    }
}

int32_t accountServiceSetMathProduct(AccountServiceHandle handle, uint32_t product, int32_t enabled)
{
    if (handle == nullptr || (enabled != 0 && enabled != 1))
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return reinterpret_cast<AccountService*>(handle)->setMathEnabled(product, enabled != 0);
    }
    catch (...)
    {
        return ACCOUNT_UNAVAILABLE;
    }
}