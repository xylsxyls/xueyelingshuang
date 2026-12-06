#include <Account/AccountAPI.h>

/** 纯 C 编译单元验证公开头文件和不持有网络的客户端生命周期
@return 0通过，非零为失败检查号
*/
int RunAccountPureC(void)
{
    AccountClientHandle client = 0;
    uint32_t required = 0;
    int result = 0;
    if (accountClientCreate(101, &client) != ACCOUNT_OK || !client)
    {
        return 1;
    }
    if (accountClientSetConnection(client, 1) != ACCOUNT_OK)
    {
        result = 2;
    }
    if (!result && (accountClientBuildRequest(client, ACCOUNT_QUERY_CHANNELS, 1, 0, 0, 0, 0, &required) !=
        NI_BUFFER_TOO_SMALL || required == 0))
        {
            result = 3;
        }
    if (!result && accountClientCancel(client, 1) != ACCOUNT_NOT_FOUND)
    {
        result = 4;
    }
    accountClientDestroy(client);
    return result;
}