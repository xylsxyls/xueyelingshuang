#include "NetSenderServiceGatewayHelper.h"
#include "CSystem/CSystemAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <cstring>

int32_t NetSenderServiceGatewayHelper::serviceGatewayEntropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return CSystem::secureRandomBytes(output, size) ? 0 : -1;
}

int32_t NetSenderServiceGatewayHelper::copyCompression(std::vector<uint32_t>& destination, const uint32_t* types, uint32_t count)
{
    if (count != 0 && types == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    for (uint32_t index = 0; index < count; ++index) { if (types[index] == 0) { return NI_INVALID_ARGUMENT; } }
    try
    {
        std::vector<uint32_t> copied;
        if (count != 0)
        {
            copied.assign(types, types + count);
        }
        destination.swap(copied);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetSenderServiceGatewayHelper::littleEndian(int32_t value)
{
    return integerBytes(value);
}

uint64_t NetSenderServiceGatewayHelper::littleEndian(uint64_t value)
{
    return integerBytes(value);
}

int32_t NetSenderServiceGatewayHelper::closeReason(const uint8_t* bytes)
{
    const uint32_t bits = (static_cast<uint32_t>(bytes[0]) << 24) | (static_cast<uint32_t>(bytes[1]) << 16) |
        (static_cast<uint32_t>(bytes[2]) << 8) | bytes[3];
    return bits <= INT32_MAX ? static_cast<int32_t>(bits) : -1 - static_cast<int32_t>(UINT32_MAX - bits);
}

uint64_t NetSenderServiceGatewayHelper::serviceGatewayNow()
{
    return NetInterface::monotonicMilliseconds();
}