#include "AccountTestMessage.h"
#include <cstring>

AccountTestMessage::AccountTestMessage() :
m_message(nullptr), m_good(NetInterface::messageCreate(&m_message) == NI_OK)
{
}

AccountTestMessage::~AccountTestMessage()
{
    NetInterface::messageDestroy(m_message);
}

bool AccountTestMessage::parse(const std::vector<uint8_t>& bytes)
{
    m_good = m_good && NetInterface::messageParse(m_message, bytes.empty() ? nullptr : bytes.data(),
        static_cast<uint32_t>(bytes.size())) == NI_OK;
    return m_good;
}

bool AccountTestMessage::text(int32_t key, const std::string& value)
{
    m_good = m_good && NetInterface::messageSetValue(m_message, 0, key, 4,
        reinterpret_cast<const uint8_t*>(value.data()), static_cast<uint32_t>(value.size())) == NI_OK;
    return m_good;
}

bool AccountTestMessage::number(int32_t key, int32_t value)
{
    const uint32_t input = static_cast<uint32_t>(value);
    uint8_t bytes[4];
    for (uint32_t index = 0; index < 4; ++index)
    {
        bytes[index] = static_cast<uint8_t>(input >> (8 * index));
    }
    m_good = m_good && NetInterface::messageSetValue(m_message, 0, key, 1, bytes, sizeof(bytes)) == NI_OK;
    return m_good;
}

std::vector<uint8_t> AccountTestMessage::field(int32_t key, int32_t type, uint32_t maximum)
{
    int32_t actual = 0;
    uint32_t size = 0;
    const int32_t probe = NetInterface::messageGetValue(m_message, 0, key, &actual, nullptr, 0, &size);
    if (!m_good || (probe != NI_OK && probe != NI_BUFFER_TOO_SMALL) || actual != type || size > maximum)
    {
        m_good = false;
        return std::vector<uint8_t>();
    }
    std::vector<uint8_t> bytes(size);
    m_good = NetInterface::messageGetValue(m_message, 0, key, &actual, bytes.empty() ? nullptr : bytes.data(), size, &size) == NI_OK &&
        actual == type && size == bytes.size();
    return m_good ? bytes : std::vector<uint8_t>();
}

std::string AccountTestMessage::text(int32_t key)
{
    const std::vector<uint8_t> bytes = field(key, 4, 8192);
    return std::string(bytes.begin(), bytes.end());
}

int32_t AccountTestMessage::number(int32_t key)
{
    const std::vector<uint8_t> bytes = field(key, 1, 4);
    if (bytes.size() != 4)
    {
        m_good = false;
        return 0;
    }
    uint32_t value = 0;
    for (uint32_t index = 0; index < 4; ++index)
    {
        value |= static_cast<uint32_t>(bytes[index]) << (index * 8);
    }
    int32_t result = 0;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

uint64_t AccountTestMessage::time(int32_t key)
{
    const std::vector<uint8_t> bytes = field(key, 2, 8);
    if (bytes.size() != 8)
    {
        m_good = false;
        return 0;
    }
    uint64_t value = 0;
    for (uint32_t index = 0; index < 8; ++index)
    {
        value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
    }
    return value;
}

std::vector<uint8_t> AccountTestMessage::encode()
{
    std::vector<uint8_t> bytes(8192);
    uint32_t size = 0;
    m_good = m_good && NetInterface::messageEncode(m_message, bytes.data(), static_cast<uint32_t>(bytes.size()), &size) == NI_OK;
    bytes.resize(m_good ? size : 0);
    return bytes;
}

bool AccountTestMessage::good() const
{
    return m_good;
}