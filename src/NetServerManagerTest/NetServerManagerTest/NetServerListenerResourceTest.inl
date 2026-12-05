#pragma once
#include "NetGatewayNodeTestAccess.h"

template<class Field, class Owner>
Field& NetServerListenerResourceTest::handshakeField(Owner& owner)
{
    return owner.*netNodeTestMember(NetServerHandshakeField<Owner, Field>());
}