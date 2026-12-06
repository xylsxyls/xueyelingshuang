#define ACCOUNT_USE_C
#include "Account/AccountAPI.h"
#include "../../AccountServer/AccountServer/AccountServiceAPI.h"
#include "AccountCProbe.h"

int32_t accountPureCProbe(void)
{
    AccountClientHandle client = (AccountClientHandle)(uintptr_t)1;
    AccountServiceHandle service = (AccountServiceHandle)(uintptr_t)1;
    const uint8_t relative[] = "relative.sqlite";
    uint32_t required = 0;
    uint8_t output[8192];
    if (accountClientCreate(0, &client) != ACCOUNT_INVALID || client != 0)
    {
        return 1;
    }
    if (accountServiceOpen(relative, sizeof(relative) - 1, 1, &service) != ACCOUNT_INVALID || service != 0)
    {
        return 2;
    }
    if (accountClientCreate(101, &client) != ACCOUNT_OK || client == 0)
    {
        return 3;
    }
    if (accountClientSetConnection(client, UINT64_C(0x100000007)) != ACCOUNT_OK)
    {
        accountClientDestroy(client);
        return 4;
    }
    if (accountClientCopyState(client, 0, 0, &required) != -4 || required == 0 || required > sizeof(output))
    {
        accountClientDestroy(client);
        return 5;
    }
    if (accountClientCopyState(client, output, sizeof(output), &required) != 0)
    {
        accountClientDestroy(client);
        return 6;
    }
    accountClientDestroy(client);
    accountClientDestroy(0);
    accountServiceClose(0);
    return 0;
}