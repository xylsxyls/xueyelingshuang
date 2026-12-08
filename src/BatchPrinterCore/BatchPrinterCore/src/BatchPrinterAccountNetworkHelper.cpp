#include "BatchPrinterAccountNetworkHelper.h"
#include "CorrespondParam/CorrespondParamAPI.h"

bool BatchPrinterAccountNetworkHelper::desktop()
{
    return std::is_same<NetSenderBackend, NetSenderDesktopBackend>::value;
}

int32_t BatchPrinterAccountNetworkHelper::configureHost(const NetHostFunctions* functions)
{
    return host<NetSenderBackend>(functions, std::is_same<NetSenderBackend, NetSenderDesktopBackend>());
}

int32_t BatchPrinterAccountNetworkHelper::connect(NetSenderClient* handle,
    const BatchPrinterCoreAccountConfig& config, const NetWorkClientOptions& options, NetSessionListener* listener)
{
    const int32_t configured = gateway<NetSenderBackend>(handle, config.m_gatewayPid,
        std::is_same<NetSenderBackend, NetSenderDesktopBackend>());
    if (configured != NI_OK)
    {
        return configured;
    }
    NetSenderGatewayOptions gatewayOptions = {};
    gatewayOptions.m_network = options;
    return NetSender::instance().connectServiceGateway(handle, PROJECT_BATCH_PRINTER, gatewayOptions, listener);
}