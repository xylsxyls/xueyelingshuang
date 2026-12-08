#include "BatchPrinterCoreAccountC.h"
#include "BatchPrinterAccount.h"
#define ACCOUNT_USE_C
#include "Account/AccountAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <cstring>

int32_t batchPrinterAccountConfigureNetworkHost(const NetHostFunctions* functions)
{
    try
    {
        return BatchPrinterAccount::configureNetworkHost(functions);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

void batchPrinterAccountDefaultConfig(BatchPrinterCoreAccountConfig* config)
{
    if (config != nullptr)
    {
        *config = BatchPrinterCoreAccountConfig();
    }
}

BatchPrinterAccountHandle batchPrinterAccountCreate()
{
    try
    {
        return reinterpret_cast<BatchPrinterAccountHandle>(new BatchPrinterAccount);
    }
    catch (...)
    {
        return nullptr;
    }
}

int32_t batchPrinterAccountStart(BatchPrinterAccountHandle handle, const BatchPrinterCoreAccountConfig* config)
{
    if (!handle || !config)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return reinterpret_cast<BatchPrinterAccount*>(handle)->start(*config);
    }
    catch (...)
    {
        return ACCOUNT_UNAVAILABLE;
    }
}

int32_t batchPrinterAccountSubmit(BatchPrinterAccountHandle handle, uint32_t action, const char* login, const char* password,
                               const char* answer)
{
    if (!handle)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return reinterpret_cast<BatchPrinterAccount*>(handle)->submit(action, login, password, answer);
    }
    catch (...)
    {
        return ACCOUNT_UNAVAILABLE;
    }
}

int32_t batchPrinterAccountSnapshot(BatchPrinterAccountHandle handle, BatchPrinterCoreAccountSnapshot* snapshot)
{
    if (!snapshot || snapshot->m_structSize != sizeof(*snapshot))
    {
        return ACCOUNT_INVALID;
    }
    if (!handle)
    {
        std::memset(snapshot, 0, sizeof(*snapshot));
        snapshot->m_structSize = sizeof(*snapshot);
        return ACCOUNT_INVALID;
    }
    try
    {
        return reinterpret_cast<BatchPrinterAccount*>(handle)->snapshot(*snapshot);
    }
    catch (...)
    {
        std::memset(snapshot, 0, sizeof(*snapshot));
        snapshot->m_structSize = sizeof(*snapshot);
        return ACCOUNT_UNAVAILABLE;
    }
}

void batchPrinterAccountStop(BatchPrinterAccountHandle handle)
{
    if (handle)
    {
        try
        {
            reinterpret_cast<BatchPrinterAccount*>(handle)->stop();
        }
        catch (...)
        {

        }
    }
}

void batchPrinterAccountFinish(BatchPrinterAccountHandle handle)
{
    if (handle)
    {
        try
        {
            reinterpret_cast<BatchPrinterAccount*>(handle)->finish();
        }
        catch (...)
        {

        }
    }
}

void batchPrinterAccountDestroy(BatchPrinterAccountHandle handle)
{
    try
    {
        delete reinterpret_cast<BatchPrinterAccount*>(handle);
    }
    catch (...)
    {

    }
}