#include "SplitViewerCoreAccountMessage.h"

SplitViewerCoreAccountMessage::SplitViewerCoreAccountMessage() :
m_message(nullptr)
{
    NetInterface::messageCreate(&m_message);
}

SplitViewerCoreAccountMessage::~SplitViewerCoreAccountMessage()
{
    NetInterface::messageDestroy(m_message);
}

bool SplitViewerCoreAccountMessage::parse(const uint8_t* bytes, uint32_t size)
{
    return m_message != nullptr && size <= 8192 && NetInterface::messageParse(m_message, bytes, size) == NI_OK;
}

bool SplitViewerCoreAccountMessage::text(uint32_t field, const std::string& value)
{
    return m_message != nullptr && value.size() <= 8192 && NetInterface::messageSetValue(m_message, 0, field, 4,
        reinterpret_cast<const uint8_t*>(value.data()), static_cast<uint32_t>(value.size())) == NI_OK;
}

bool SplitViewerCoreAccountMessage::number(uint32_t field, int32_t value)
{
    uint8_t bytes[4];
    for (uint32_t index = 0; index < 4; ++index)
    {
        bytes[index] = static_cast<uint8_t>(static_cast<uint32_t>(value) >> (index * 8));
    }
    return m_message != nullptr && NetInterface::messageSetValue(m_message, 0, field, 1, bytes, sizeof(bytes)) == NI_OK;
}

std::string SplitViewerCoreAccountMessage::text(uint32_t field) const
{
    uint8_t bytes[8192];
    uint32_t size = 0;
    int32_t type = 0;
    if (m_message == nullptr || NetInterface::messageGetValue(m_message, 0, field, &type,
        bytes, sizeof(bytes), &size) != NI_OK || type != 4)
    {
        return std::string();
    }
    return std::string(reinterpret_cast<const char*>(bytes), size);
}

int64_t SplitViewerCoreAccountMessage::number(uint32_t field) const
{
    uint8_t bytes[8] = {};
    uint32_t size = 0;
    int32_t type = 0;
    if (m_message == nullptr || NetInterface::messageGetValue(m_message, 0, field, &type, bytes, sizeof(bytes), &size) != NI_OK ||
        !((type == 1 && size == 4) || (type == 2 && size == 8)))
    {
        return 0;
    }
    uint64_t value = 0;
    for (uint32_t index = 0; index < size; ++index)
    {
        value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
    }
    return size == 4 ? static_cast<int32_t>(value) : static_cast<int64_t>(value);
}

bool SplitViewerCoreAccountMessage::encode(std::vector<uint8_t>& bytes) const
{
    std::vector<uint8_t> result(8192);
    uint32_t size = 0;
    if (m_message == nullptr || NetInterface::messageEncode(m_message, result.data(),
        static_cast<uint32_t>(result.size()), &size) != NI_OK)
    {
        return false;
    }
    result.resize(size);
    bytes.swap(result);
    return true;
}