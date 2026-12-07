#include "CookGatewayMessage.h"
#include <cstring>
#include <limits.h>

CookGatewayMessage::CookGatewayMessage() :
m_handle(nullptr),
m_error(NI_OK)
{
    m_error = NetInterface::messageCreate(&m_handle);
}
CookGatewayMessage::~CookGatewayMessage()
{
    NetInterface::messageDestroy(m_handle);
}
bool CookGatewayMessage::parse(const uint8_t* bytes, uint32_t size)
{
    if (m_error != NI_OK)
    {
        return false;
    }
    m_error = NetInterface::messageParse(m_handle, bytes, size);
    return m_error == NI_OK;
}
bool CookGatewayMessage::get(uint32_t key, int32_t expected, uint32_t limit, std::vector<uint8_t>& bytes, bool optional) const
{
    bytes.clear();
    if (m_error != NI_OK || key > INT32_MAX)
    {
        return false;
    }
    int32_t type = 0;
    uint32_t size = 0;
    int32_t result = NetInterface::messageGetValue(m_handle, 0, static_cast<int32_t>(key), &type, nullptr, 0, &size);
    if (result == NI_NOT_FOUND)
    {
        return optional;
    }
    if ((result != NI_OK && result != NI_BUFFER_TOO_SMALL) || type != expected || size > limit)
    {
        return false;
    }
    bytes.resize(size);
    result =
        NetInterface::messageGetValue(m_handle, 0, static_cast<int32_t>(key), &type, bytes.empty() ? nullptr : bytes.data(), size, &size);
    return result == NI_OK;
}
bool CookGatewayMessage::string(uint32_t key, std::string& text, uint32_t limit, bool optional) const
{
    std::vector<uint8_t> bytes;
    text.clear();
    if (!get(key, 4, limit, bytes, optional))
    {
        return false;
    }
    if (!bytes.empty())
    {
        text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
    return text.find('\0') == std::string::npos;
}
bool CookGatewayMessage::integer(uint32_t key, int32_t& value) const
{
    std::vector<uint8_t> bytes;
    value = 0;
    if (!get(key, 1, 4, bytes) || bytes.size() != 4)
    {
        return false;
    }
    uint32_t raw = 0;
    for (uint32_t index = 0; index < 4; ++index)
    {
        raw |= static_cast<uint32_t>(bytes[index]) << (index * 8);
    }
    std::memcpy(&value, &raw, sizeof(value));
    return true;
}
bool CookGatewayMessage::time(uint32_t key, int64_t& value) const
{
    std::vector<uint8_t> bytes;
    value = 0;
    if (!get(key, 2, 8, bytes) || bytes.size() != 8)
    {
        return false;
    }
    uint64_t raw = 0;
    for (uint32_t index = 0; index < 8; ++index)
    {
        raw |= static_cast<uint64_t>(bytes[index]) << (index * 8);
    }
    if (raw > INT64_MAX)
    {
        return false;
    }
    value = static_cast<int64_t>(raw);
    return true;
}
bool CookGatewayMessage::set(uint32_t key, int32_t type, const uint8_t* bytes, uint32_t size)
{
    if (m_error == NI_OK)
    {
        m_error = NetInterface::messageSetValue(m_handle, 0, static_cast<int32_t>(key), type, bytes, size);
    }
    return m_error == NI_OK;
}
bool CookGatewayMessage::setString(uint32_t key, const std::string& text)
{
    return set(key, 4, reinterpret_cast<const uint8_t*>(text.data()), static_cast<uint32_t>(text.size()));
}
bool CookGatewayMessage::setInteger(uint32_t key, int32_t value)
{
    uint32_t raw = 0;
    std::memcpy(&raw, &value, sizeof(raw));
    uint8_t bytes[4] = {};
    for (uint32_t index = 0; index < 4; ++index)
    {
        bytes[index] = static_cast<uint8_t>(raw >> (index * 8));
    }
    return set(key, 1, bytes, sizeof(bytes));
}
bool CookGatewayMessage::encode(std::vector<uint8_t>& bytes) const
{
    bytes.clear();
    if (m_error != NI_OK)
    {
        return false;
    }
    uint32_t size = 0;
    const int32_t result = NetInterface::messageEncode(m_handle, nullptr, 0, &size);
    if ((result != NI_OK && result != NI_BUFFER_TOO_SMALL) || size > 1048560)
    {
        return false;
    }
    bytes.resize(size);
    return NetInterface::messageEncode(m_handle, bytes.empty() ? nullptr : bytes.data(), size, &size) == NI_OK;
}
int32_t CookGatewayMessage::code() const
{
    int32_t code = -1;
    uint32_t size = 0;
    const int32_t result = NetInterface::messageGetCode(m_handle, &code, nullptr, 0, &size);
    return result == NI_OK || result == NI_BUFFER_TOO_SMALL ? code : -1;
}