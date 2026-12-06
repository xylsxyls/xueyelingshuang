// 在选定提供方的正式C头文件之后包含；所有回收仍由创建提供方执行。
/** 创建对应提供方句柄，失败保持输出为空 */
static int32_t ProviderCreateMode(const NetInterfaceClientCallbacks* callbacks, AccountNetworkHandle* handle, int32_t parallel)
{
    *handle = nullptr;
    NetSenderClientHandle client = nullptr;
    int32_t result = netSenderClientCreate(callbacks, &client);
    if (result == NI_OK)
    {
        result = netSenderClientConfigureDispatch(client, parallel);
    }
    if (result != NI_OK)
    {
        netSenderClientDestroy(client); return result;
    }
    *handle = reinterpret_cast<AccountNetworkHandle>(client);
    return NI_OK;
}

/** 创建串行post模式的对应提供方句柄 */
static int32_t ProviderCreate(const NetInterfaceClientCallbacks* callbacks, AccountNetworkHandle* handle)
{
    return ProviderCreateMode(callbacks, handle, 0);
}

/** 仅转交测试借用句柄与参数，返回正式接口结果 */
static int32_t ProviderConnect(AccountNetworkHandle handle, uint32_t product, int32_t pid, const NetInterfaceClientOptions* options)
{
    return netSenderClientConnectService(reinterpret_cast<NetSenderClientHandle>(handle), product, pid, options);
}

/** 仅转交测试借用句柄与参数，返回正式接口结果 */
static int32_t ProviderPoll(AccountNetworkHandle handle)
{
    return netSenderClientPoll(reinterpret_cast<NetSenderClientHandle>(handle));
}

/** 仅转交测试借用句柄与参数，返回正式接口结果 */
static int32_t ProviderBegin(AccountNetworkHandle handle, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t* request)
{
    return netSenderClientBegin(reinterpret_cast<NetSenderClientHandle>(handle), product, operation, timeout, request);
}

/** 仅转交测试借用句柄与参数，返回正式接口结果 */
static int32_t ProviderPost(AccountNetworkHandle handle, uint64_t request, const uint8_t* bytes, uint32_t size)
{
    return netSenderClientPost(reinterpret_cast<NetSenderClientHandle>(handle), request, bytes, size);
}

/** 仅转交测试借用句柄与参数，返回正式接口结果 */
static int32_t ProviderSend(AccountNetworkHandle handle, uint64_t request, const uint8_t* bytes, uint32_t size)
{
    return netSenderClientSend(reinterpret_cast<NetSenderClientHandle>(handle), request, bytes, size);
}

/** 仅转交测试借用句柄与参数，返回正式接口结果 */
static int32_t ProviderCancel(AccountNetworkHandle handle, uint64_t request)
{
    return netSenderClientCancel(reinterpret_cast<NetSenderClientHandle>(handle), request);
}

/** 仅转交测试借用句柄与参数，返回正式接口结果 */
static int32_t ProviderClose(AccountNetworkHandle handle, int32_t reason)
{
    return netSenderClientClose(reinterpret_cast<NetSenderClientHandle>(handle), reason);
}

/** 仅转交测试借用句柄与参数，返回正式接口结果 */
static int32_t ProviderState(AccountNetworkHandle handle, uint64_t* generation, int32_t* ready)
{
    return netSenderClientState(reinterpret_cast<NetSenderClientHandle>(handle), generation, ready);
}

/** 仅转交测试借用句柄与参数，返回正式接口结果 */
static int32_t ProviderDestroy(AccountNetworkHandle handle)
{
    return netSenderClientDestroy(reinterpret_cast<NetSenderClientHandle>(handle));
}