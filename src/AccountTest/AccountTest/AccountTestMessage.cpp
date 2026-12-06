#include "AccountTestMessage.h"
#include "Account/AccountAPI.h"
#include <cstring>

AccountTestMessage::AccountTestMessage() : m_message(nullptr), m_good(false)
{
    m_good = NetInterface::messageCreate(&m_message) == NI_OK;
}

AccountTestMessage::~AccountTestMessage()
{
    NetInterface::messageDestroy(m_message);
}

bool AccountTestMessage::parse(const uint8_t* data, uint32_t size)
{
    m_good = m_message != nullptr && NetInterface::messageParse(m_message, data, size) == NI_OK;
    return m_good;
}

void AccountTestMessage::writeString(int32_t field, const std::string& value)
{
    m_good = m_good && NetInterface::messageSetValue(m_message, 0, field, 4,
        reinterpret_cast<const uint8_t*>(value.data()), static_cast<uint32_t>(value.size())) == NI_OK;
}

void AccountTestMessage::writeInt(int32_t field, int32_t value)
{
    uint8_t bytes[4];
    for (uint32_t i = 0; i < 4; ++i) bytes[i] = static_cast<uint8_t>(static_cast<uint32_t>(value) >> (i * 8));
    m_good = m_good && NetInterface::messageSetValue(m_message, 0, field, 1, bytes, sizeof(bytes)) == NI_OK;
}

void AccountTestMessage::writeTime(int32_t field, int64_t value)
{
    uint8_t bytes[8];
    for (uint32_t i = 0; i < 8; ++i) bytes[i] = static_cast<uint8_t>(static_cast<uint64_t>(value) >> (i * 8));
    m_good = m_good && value >= 0 && NetInterface::messageSetValue(m_message, 0, field, 2, bytes, sizeof(bytes)) == NI_OK;
}

void AccountTestMessage::writeResult(int32_t result)
{
    writeInt(ACCOUNT_FIELD_RESULT, result);
    m_good = m_good && NetInterface::messageSetCode(m_message, result, nullptr, 0) == NI_OK;
}

bool AccountTestMessage::readString(int32_t field, std::string& value, uint32_t maximum)
{
    int32_t type = 0;
    uint32_t size = 0;
    const int32_t status = NetInterface::messageGetValue(m_message, 0, field, &type, nullptr, 0, &size);
    if ((status != NI_OK && status != NI_BUFFER_TOO_SMALL) || type != 4 || size > maximum) return false;
    std::vector<uint8_t> bytes(size);
    if (NetInterface::messageGetValue(m_message, 0, field, &type, bytes.empty() ? nullptr : bytes.data(), size, &size) != NI_OK) return false;
    value.assign(bytes.begin(), bytes.end());
    return true;
}

bool AccountTestMessage::readInt(int32_t field, int32_t& value)
{
    int32_t type = 0;
    uint32_t size = 0;
    uint8_t bytes[4];
    if (NetInterface::messageGetValue(m_message, 0, field, &type, bytes, sizeof(bytes), &size) != NI_OK || type != 1 || size != 4) return false;
    const uint32_t bits = bytes[0] | (static_cast<uint32_t>(bytes[1]) << 8) |
        (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
    std::memcpy(&value, &bits, sizeof(value));
    return true;
}

bool AccountTestMessage::encode(std::vector<uint8_t>& output)
{
    uint8_t bytes[8192];
    uint32_t size = 0;
    if (!m_good || NetInterface::messageEncode(m_message, bytes, sizeof(bytes), &size) != NI_OK) return false;
    output.assign(bytes, bytes + size);
    NetInterface::wipe(bytes, sizeof(bytes));
    return true;
}