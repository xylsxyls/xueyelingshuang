#include "AccountNetworkTransport.h"
#define NET_SENDER_USE_C
#include "NetPeer/NetSenderAPI.h"
// NetWorkConfigureHost has already installed this module's shared Peer host.
#include "AccountProviderTransport.inl"

const AccountNetworkFunctions& AccountPeerFunctions()
{
    static const AccountNetworkFunctions functions = {
        nullptr, ProviderCreate, ProviderConnect, ProviderPoll,
        ProviderBegin, ProviderPost, ProviderSend, ProviderCancel, ProviderClose,
        ProviderState, ProviderDestroy, nullptr};
    return functions;
}