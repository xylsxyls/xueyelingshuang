template<class Handle>
bool NetInterfaceFactoryHelper::tlsFactoryOutputsOverlap(Handle* handle, int32_t* detail, const NetInterfaceTlsOptions* options,
    const NetConnectionPoolConfig* pools, const CEncodeDecodeTlsQueueLimits* limits)
{
    // data/size 为本次借用区间；任一输出槽覆盖该区间则返回 true，不写入输入或输出。
    const auto overlapsOutput = [&](const void* data, size_t size) -> bool
    {
        return NetInterfaceFileGuard::overlap(handle, sizeof(*handle), data, size) ||
            NetInterfaceFileGuard::overlap(detail, sizeof(*detail), data, size);
    };
    if (NetInterfaceFileGuard::overlap(handle, sizeof(*handle), detail, sizeof(*detail)) ||
        overlapsOutput(options, sizeof(*options)) || overlapsOutput(pools, sizeof(*pools)) ||
        overlapsOutput(limits, sizeof(*limits)))
    {
        return true;
    }
    if (!options) { return false; }
    if (options->server == 1)
    {
        return overlapsOutput(options->certificate, options->certificateSize) ||
            overlapsOutput(options->privateKey, options->privateKeySize);
    }
    // DNS 名最多 253 字节，另有一个结束符。
    return options->server == 0 && (overlapsOutput(options->authority, options->authoritySize) ||
        outputOverlapsName(handle, sizeof(*handle), options->hostname, 254) ||
        outputOverlapsName(detail, sizeof(*detail), options->hostname, 254));
}

template<class Config>
int32_t NetInterfaceFactoryHelper::createRequestTable(const Config& config, NetInterfaceRequestsHandle* handle)
{
    try
    {
        std::unique_ptr<NetInterfaceRequests> requests(new NetInterfaceRequests(config));
        const int32_t initialized = requests->status();
        if (initialized != NI_OK)
        {
            return initialized;
        }
        *handle = reinterpret_cast<NetInterfaceRequestsHandle>(requests.release());
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}