#include "NetInterfaceMacro.h"
#include "NetInterfaceCompression.h"
#include "NetInterface.h"
#include "NetInterfaceFileTypes.h"
#include "NetInterfaceFileGuard.h"
#include "Compress/CompressAPI.h"
#include <cstring>
#include <new>
#include <vector>

bool NetInterfaceCompression::supports(const NetInterfaceFrame& frame)
{
    return (frame.m_kind == NI_REQUEST || frame.m_kind == NI_RESPONSE) &&
        (frame.m_messageType < NI_FILE_OPEN_UPLOAD || frame.m_messageType > NI_FILE_REVOKE_SCOPE);
}

/** 按选定帧格式编码白名单RPC；容量不足时返回该格式所需的实际长度。 */
static int32_t EncodeRpcFrame(bool fixed, const NetInterfaceFrame& frame, uint8_t* output, uint32_t capacity, uint32_t& required,
    uint32_t minPayload, int32_t level)
{
    if (NetInterfaceFileGuard::overlapsFrameLength(frame, output, capacity, required))
    {
        return NI_INVALID_ARGUMENT;
    }
    required = 0;
    if (level < 0 || level > 9 || (output == nullptr && capacity != 0)) { return NI_INVALID_ARGUMENT; }
    typedef int32_t (*FrameEncoder)(const NetInterfaceFrame&, uint8_t*, uint32_t, uint32_t&);
    const FrameEncoder encode = fixed ? static_cast<FrameEncoder>(&NetInterface::fixedEncode) : &NetInterface::encodeCompact;
    uint32_t raw = 0;
    const int32_t validation = encode(frame, nullptr, 0, raw);
    if (validation != NI_BUFFER_TOO_SMALL) { return validation; }
    if (!NetInterfaceCompression::supports(frame) || frame.m_payloadSize == 0 || frame.m_payloadSize < minPayload)
    {
        return encode(frame, output, capacity, required);
    }
    try
    {
        uint32_t size = Compress::rawCompressBound(frame.m_payloadSize);
        if (size == 0)
        {
            return NI_LIMIT_EXCEEDED;
        }
        std::vector<uint8_t> zipped(static_cast<size_t>(size) + 8);
        std::memcpy(zipped.data(), "NZC2", 4);
        for (uint32_t index = 0; index < 4; ++index) { zipped[4 + index] = static_cast<uint8_t>(frame.m_payloadSize >> (24 - index * 8)); }
        const int32_t status = Compress::rawCompress(zipped.data() + 8, size, frame.m_payload, frame.m_payloadSize, level);
        if (status != COMPRESS_OK) { return status == COMPRESS_NO_MEMORY ? NI_NO_MEMORY : NI_PROTOCOL_ERROR; }
        if (size + 8 > frame.m_payloadSize - frame.m_payloadSize / 12)
        {
            return encode(frame, output, capacity, required);
        }
        NetInterfaceFrame compressed = frame;
        compressed.m_payload = zipped.data();
        compressed.m_payloadSize = static_cast<uint32_t>(size + 8);
        const int32_t measured = encode(compressed, nullptr, 0, required);
        if (measured != NI_BUFFER_TOO_SMALL || capacity < required) { return measured; }
        if (NetInterfaceFileGuard::overlap(frame.m_payload, frame.m_payloadSize, output, required))
        {
            required = 0;
            return NI_INVALID_ARGUMENT;
        }
        const int32_t result = encode(compressed, output, capacity, required);
        if (result == NI_OK)
        {
            if (fixed) { output[31] = 1; }
            else { output[0] = 0xe5; } // 完整紧凑头，正文为NZC2。
        }
        return result;
    }
    catch (...) { return NI_NO_MEMORY; }
}

int32_t NetInterfaceCompression::encode(const NetInterfaceFrame& frame, uint8_t* output, uint32_t capacity, uint32_t& required,
    uint32_t minPayload, int32_t level)
{
    return EncodeRpcFrame(false, frame, output, capacity, required, minPayload, level);
}

int32_t NetInterfaceCompression::fixedEncode(const NetInterfaceFrame& frame, uint8_t* output, uint32_t capacity, uint32_t& required,
    uint32_t minPayload, int32_t level)
{
    return EncodeRpcFrame(true, frame, output, capacity, required, minPayload, level);
}

int32_t NetInterfaceCompression::decode(const uint8_t* input, uint32_t size, uint32_t limit, uint8_t*& output, uint32_t& length)
{
    output = nullptr;
    length = 0;
    if (input == nullptr || size < 9 || std::memcmp(input, "NZC2", 4) != 0)
    {
        return NI_PROTOCOL_ERROR;
    }
    uint32_t original = 0;
    for (uint32_t index = 0; index < 4; ++index) { original = (original << 8) | input[4 + index]; }
    if (original == 0 || original > limit) { return NI_LIMIT_EXCEEDED; }
    uint8_t* bytes = new (std::nothrow) uint8_t[original];
    if (bytes == nullptr) { return NI_NO_MEMORY; }
    uint32_t actual = original;
    uint32_t source = size - 8;
    const int32_t status = Compress::rawUncompress(bytes, actual, input + 8, source);
    if (status != COMPRESS_OK || actual != original || source != size - 8)
    {
        NetInterface::wipe(bytes, original);
        delete[] bytes;
        return status == COMPRESS_NO_MEMORY ? NI_NO_MEMORY : NI_PROTOCOL_ERROR;
    }
    output = bytes;
    length = original;
    return NI_OK;
}