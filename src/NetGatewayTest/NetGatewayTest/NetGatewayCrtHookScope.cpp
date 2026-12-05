#include "NetGatewayCrtHookScope.h"

#if defined(_WIN32) && defined(_DEBUG)
NetGatewayCrtHookScope::NetGatewayCrtHookScope() :
m_previous(_CrtSetAllocHook(nullptr))
{

}

NetGatewayCrtHookScope::~NetGatewayCrtHookScope()
{
    _CrtSetAllocHook(m_previous);
}
#endif