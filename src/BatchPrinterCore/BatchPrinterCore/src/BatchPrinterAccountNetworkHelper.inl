template<class Backend>
int32_t BatchPrinterAccountNetworkHelper::host(const NetHostFunctions*, std::true_type)
{
    return NI_NOT_SUPPORTED;
}

template<class Backend>
int32_t BatchPrinterAccountNetworkHelper::host(const NetHostFunctions* functions, std::false_type)
{
    return functions ? Backend::configureHost(*functions) : NI_INVALID_ARGUMENT;
}

template<class Backend>
int32_t BatchPrinterAccountNetworkHelper::gateway(NetSenderClient* client, int32_t pid, std::true_type)
{
    return Backend::configureGateway(client, pid);
}

template<class Backend>
int32_t BatchPrinterAccountNetworkHelper::gateway(NetSenderClient*, int32_t pid, std::false_type)
{
    return pid == 0 ? NI_OK : NI_INVALID_ARGUMENT;
}