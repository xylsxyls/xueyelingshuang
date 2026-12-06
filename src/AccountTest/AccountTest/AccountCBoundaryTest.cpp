#define ACCOUNT_USE_C
#include <Account/AccountAPI.h>
#include "AccountTestMessage.h"

int RunAccountCBoundaries()
{
    AccountClientHandle client = nullptr;
    if (accountClientCreate(0, &client) != ACCOUNT_INVALID || client || accountClientCreate(103, &client) != ACCOUNT_OK)
    {
        return 1;
    }
    uint8_t output[8192];
    uint32_t size = 99;
    int result = 0;
    if (accountClientSetConnection(client, 1) != ACCOUNT_OK ||
        accountClientBuildRequest(client, ACCOUNT_QUERY_CHANNELS, 1, nullptr, 1, output, sizeof(output), &size) != NI_INVALID_ARGUMENT || size != 0)
        {
            result = 2;
        }
    for (uint64_t id = 1; !result && id <= 16; ++id)
        if (accountClientBuildRequest(client, ACCOUNT_QUERY_CHANNELS, id, nullptr, 0, output, sizeof(output), &size) != NI_OK)
        {
            result = 3;
        }
    if (!result && accountClientBuildRequest(client, ACCOUNT_QUERY_CHANNELS, 17, nullptr, 0, output, sizeof(output), &size) != NI_LIMIT_EXCEEDED)
    {
        result = 4;
    }
    AccountTestMessage response;
    response.writeResult(ACCOUNT_OK);
    response.writeInt(ACCOUNT_FIELD_PRODUCT, 101);
    std::vector<uint8_t> bytes;
    if (!response.encode(bytes))
    {
        result = 5;
    }
    if (!result && accountClientApplyResponse(client, 1, 1, ACCOUNT_QUERY_CHANNELS, 1, bytes.data(), static_cast<uint32_t>(bytes.size())) == ACCOUNT_OK)
    {
        result = 6;
    }
    if (!result && (accountClientSetConnection(client, 0) != ACCOUNT_OK || accountClientSetConnection(client, 2) != ACCOUNT_OK ||
        accountClientSetConnection(client, 1) != ACCOUNT_INVALID || accountClientCancel(client, 2) != ACCOUNT_NOT_FOUND))
        {
            result = 7;
        }
    accountClientDestroy(client);
    return result;
}