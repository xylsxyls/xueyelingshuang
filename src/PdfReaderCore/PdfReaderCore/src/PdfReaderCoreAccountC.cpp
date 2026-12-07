#include "PdfReaderCoreAccountC.h"
#include "PdfReaderAccount.h"
#define ACCOUNT_USE_C
#include "Account/AccountAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <cstring>

int32_t pdfReaderAccountConfigureNetworkHost(const NetHostFunctions* functions)
{
    try
    {
        return PdfReaderAccount::configureNetworkHost(functions);
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

void pdfReaderAccountDefaultConfig(PdfReaderCoreAccountConfig* config)
{
    if (config != nullptr)
    {
        *config = PdfReaderCoreAccountConfig();
    }
}

PdfReaderAccountHandle pdfReaderAccountCreate()
{
    try
    {
        return reinterpret_cast<PdfReaderAccountHandle>(new PdfReaderAccount);
    }
    catch (...)
    {
        return nullptr;
    }
}

int32_t pdfReaderAccountStart(PdfReaderAccountHandle handle, const PdfReaderCoreAccountConfig* config)
{
    if (!handle || !config)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return reinterpret_cast<PdfReaderAccount*>(handle)->start(*config);
    }
    catch (...)
    {
        return ACCOUNT_UNAVAILABLE;
    }
}

int32_t pdfReaderAccountSubmit(PdfReaderAccountHandle handle, uint32_t action, const char* login, const char* password,
                               const char* answer)
{
    if (!handle)
    {
        return ACCOUNT_INVALID;
    }
    try
    {
        return reinterpret_cast<PdfReaderAccount*>(handle)->submit(action, login, password, answer);
    }
    catch (...)
    {
        return ACCOUNT_UNAVAILABLE;
    }
}

int32_t pdfReaderAccountSnapshot(PdfReaderAccountHandle handle, PdfReaderCoreAccountSnapshot* snapshot)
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
        return reinterpret_cast<PdfReaderAccount*>(handle)->snapshot(*snapshot);
    }
    catch (...)
    {
        std::memset(snapshot, 0, sizeof(*snapshot));
        snapshot->m_structSize = sizeof(*snapshot);
        return ACCOUNT_UNAVAILABLE;
    }
}

void pdfReaderAccountStop(PdfReaderAccountHandle handle)
{
    if (handle)
    {
        try
        {
            reinterpret_cast<PdfReaderAccount*>(handle)->stop();
        }
        catch (...)
        {

        }
    }
}

void pdfReaderAccountFinish(PdfReaderAccountHandle handle)
{
    if (handle)
    {
        try
        {
            reinterpret_cast<PdfReaderAccount*>(handle)->finish();
        }
        catch (...)
        {

        }
    }
}

void pdfReaderAccountDestroy(PdfReaderAccountHandle handle)
{
    try
    {
        delete reinterpret_cast<PdfReaderAccount*>(handle);
    }
    catch (...)
    {

    }
}