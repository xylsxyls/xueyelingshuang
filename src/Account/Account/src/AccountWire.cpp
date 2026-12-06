#include "AccountWire.h"
#include "AccountTypes.h"
#include <cstring>

AccountWire::AccountWire() :
m_message(nullptr),
m_error(NetInterface::messageCreate(&m_message))
{
}

AccountWire::~AccountWire()
{
    NetInterface::messageDestroy(m_message);
}

bool AccountWire::parse(const uint8_t* data, uint32_t size)
{
    if (m_error != NI_OK || size > 8192)
    {
        return false;
    }
    m_error = NetInterface::messageParse(m_message, data, size);
    return m_error == NI_OK;
}

bool AccountWire::readString(int32_t field, std::string& value, uint32_t limit, bool optional)
{
    value.clear();
    int32_t type = 0;
    uint32_t size = 0;
    const int32_t status = NetInterface::messageGetValue(m_message, 0, field, &type, nullptr, 0, &size);
    if (status == NI_NOT_FOUND)
    {
        return optional;
    }
    if (m_error != NI_OK || (status != NI_OK && status != NI_BUFFER_TOO_SMALL) || type != 4 || size > limit)
    {
        return false;
    }
    value.resize(size);
    if (NetInterface::messageGetValue(m_message, 0, field, &type,
        size != 0 ? reinterpret_cast<uint8_t*>(&value[0]) : nullptr, size, &size) != NI_OK)
    {
        NetInterface::wipe(value.empty() ? nullptr : reinterpret_cast<uint8_t*>(&value[0]), static_cast<uint32_t>(value.size()));
        value.clear();
        return false;
    }
    return value.find('\0') == std::string::npos;
}

bool AccountWire::readInt(int32_t field, int32_t& value)
{
    uint8_t bytes[4] = {};
    uint32_t size = 0;
    int32_t type = 0;
    if (m_error != NI_OK || NetInterface::messageGetValue(m_message, 0, field, &type, bytes, sizeof(bytes), &size) != NI_OK || type != 1 ||
        size != 4)
    {
        return false;
    }
    const uint32_t number = static_cast<uint32_t>(bytes[0]) | static_cast<uint32_t>(bytes[1]) << 8 | static_cast<uint32_t>(bytes[2]) << 16 |
                            static_cast<uint32_t>(bytes[3]) << 24;
    std::memcpy(&value, &number, sizeof(value));
    return true;
}

bool AccountWire::readTime(int32_t field, int64_t& value)
{
    uint8_t bytes[8] = {};
    uint32_t size = 0;
    int32_t type = 0;
    if (m_error != NI_OK || NetInterface::messageGetValue(m_message, 0, field, &type, bytes, sizeof(bytes), &size) != NI_OK || type != 2 ||
        size != 8 || bytes[7] >= 128)
    {
        return false;
    }
    uint64_t number = 0;
    for (uint32_t index = 0; index < 8; ++index)
    {
        number |= static_cast<uint64_t>(bytes[index]) << (index * 8);
    }
    value = static_cast<int64_t>(number);
    return true;
}

void AccountWire::writeString(int32_t field, const std::string& value)
{
    if (m_error == NI_OK)
    {
        m_error = NetInterface::messageSetValue(m_message, 0, field, 4, reinterpret_cast<const uint8_t*>(value.data()),
                                              static_cast<uint32_t>(value.size()));
    }
}

void AccountWire::writeInt(int32_t field, int32_t value)
{
    uint8_t bytes[4];
    for (uint32_t index = 0; index < 4; ++index)
    {
        bytes[index] = static_cast<uint8_t>(static_cast<uint32_t>(value) >> (index * 8));
    }
    if (m_error == NI_OK)
    {
        m_error = NetInterface::messageSetValue(m_message, 0, field, 1, bytes, sizeof(bytes));
    }
}

void AccountWire::writeTime(int32_t field, int64_t value)
{
    uint8_t bytes[8];
    if (value < 0)
    {
        m_error = NI_INVALID_ARGUMENT;
        return;
    }
    for (uint32_t index = 0; index < 8; ++index)
    {
        bytes[index] = static_cast<uint8_t>(static_cast<uint64_t>(value) >> (index * 8));
    }
    if (m_error == NI_OK)
    {
        m_error = NetInterface::messageSetValue(m_message, 0, field, 2, bytes, sizeof(bytes));
    }
}

void AccountWire::writeResult(int32_t result)
{
    writeInt(ACCOUNT_FIELD_RESULT, result);
    const char* text = result == ACCOUNT_OK ? "" : accountProtocolResultText(result);
    if (m_error == NI_OK)
    {
        m_error =
            NetInterface::messageSetCode(m_message, result, reinterpret_cast<const uint8_t*>(text), static_cast<uint32_t>(std::strlen(text)));
    }
}

bool AccountWire::encode(std::vector<uint8_t>& output)
{
    NetInterface::wipe(output.empty() ? nullptr : output.data(), static_cast<uint32_t>(output.size()));
    output.clear();
    if (m_error != NI_OK)
    {
        return false;
    }
    // 正文硬上限8192，避免探测长度时重复序列化整条消息。
    uint8_t bytes[8192] = {};
    uint32_t size = 0;
    const int32_t status = NetInterface::messageEncode(m_message, bytes, sizeof(bytes), &size);
    try
    {
        if (status == NI_OK)
        {
            output.assign(bytes, bytes + size);
        }
    }
    catch (...)
    {
        NetInterface::wipe(bytes, sizeof(bytes));
        throw;
    }
    NetInterface::wipe(bytes, sizeof(bytes));
    return status == NI_OK;
}

int32_t AccountWire::result()
{
    int32_t result = ACCOUNT_INVALID;
    readResult(result);
    return result;
}

bool AccountWire::readResult(int32_t& result)
{
    result = ACCOUNT_INVALID;
    int32_t code = 0;
    int32_t field = 0;
    uint32_t size = 0;
    const int32_t status = NetInterface::messageGetCode(m_message, &code, nullptr, 0, &size);
    if ((status != NI_OK && status != NI_BUFFER_TOO_SMALL) || !readInt(ACCOUNT_FIELD_RESULT, field) || code != field || code < ACCOUNT_OK ||
        code > ACCOUNT_CANCELLED)
    {
        return false;
    }
    result = code;
    return true;
}