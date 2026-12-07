#include "PdfReaderAccountNetworkHelper.h"
#include "CorrespondParam/CorrespondParamAPI.h"

bool PdfReaderAccountNetworkHelper::desktop()
{
    return std::is_same<NetSenderBackend, NetSenderDesktopBackend>::value;
}

int32_t PdfReaderAccountNetworkHelper::configureHost(const NetHostFunctions* functions)
{
    return host<NetSenderBackend>(functions, std::is_same<NetSenderBackend, NetSenderDesktopBackend>());
}

int32_t PdfReaderAccountNetworkHelper::connect(NetSenderClient* handle,
    const PdfReaderCoreAccountConfig& config, const NetWorkClientOptions& options, NetSessionListener* listener)
{
    const int32_t configured = gateway<NetSenderBackend>(handle, config.m_gatewayPid,
        std::is_same<NetSenderBackend, NetSenderDesktopBackend>());
    if (configured != NI_OK)
    {
        return configured;
    }
    NetSenderGatewayOptions gatewayOptions = {};
    gatewayOptions.m_network = options;
    return NetSender::instance().connectServiceGateway(handle, PROJECT_PDF_READER, gatewayOptions, listener);
}