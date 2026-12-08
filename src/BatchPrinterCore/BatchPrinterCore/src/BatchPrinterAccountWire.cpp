#include "BatchPrinterAccountWire.h"

BatchPrinterAccountWire::BatchPrinterAccountWire() : m_message(nullptr)
{
    if (NetInterface::messageCreate(&m_message) != NI_OK)
    {
        m_message = nullptr;
    }
}

BatchPrinterAccountWire::~BatchPrinterAccountWire()
{
    NetInterface::messageDestroy(m_message);
}

bool BatchPrinterAccountWire::good() const
{
    return m_message != nullptr;
}

bool BatchPrinterAccountWire::parse(const uint8_t* bytes, uint32_t size)
{
    return m_message != nullptr && size <= 8192 && NetInterface::messageParse(m_message, bytes, size) == NI_OK;
}

bool BatchPrinterAccountWire::text(uint32_t field, const std::string& value)
{
    return m_message != nullptr &&
           NetInterface::messageSetValue(m_message, 0, field, 4, reinterpret_cast<const uint8_t*>(value.data()),
                                       static_cast<uint32_t>(value.size())) == NI_OK;
}

std::string BatchPrinterAccountWire::text(uint32_t field) const
{
    uint8_t value[8192];
    uint32_t size = 0;
    int32_t type = 0;
    if (!m_message || NetInterface::messageGetValue(m_message, 0, field, &type, value, sizeof(value), &size) != NI_OK ||
        type != 4)
    {
        return std::string();
    }
    return std::string(reinterpret_cast<const char*>(value), size);
}

bool BatchPrinterAccountWire::number(uint32_t field, int32_t value)
{
    uint8_t bytes[4];
    for (uint32_t index = 0; index < 4; ++index)
    {
        bytes[index] = static_cast<uint8_t>(static_cast<uint32_t>(value) >> (index * 8));
    }
    return m_message != nullptr && NetInterface::messageSetValue(m_message, 0, field, 1, bytes, sizeof(bytes)) == NI_OK;
}

uint64_t BatchPrinterAccountWire::number(uint32_t field) const
{
    uint8_t bytes[8] = {};
    uint32_t size = 0;
    int32_t type = 0;
    if (!m_message || NetInterface::messageGetValue(m_message, 0, field, &type, bytes, sizeof(bytes), &size) != NI_OK ||
        !((type == 1 && size == 4 && (bytes[3] & 128) == 0) || (type == 2 && size == 8 && (bytes[7] & 128) == 0)))
    {
        return 0;
    }
    uint64_t value = 0;
    for (uint32_t index = 0; index < size; ++index)
    {
        value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
    }
    return value;
}

bool BatchPrinterAccountWire::encode(std::vector<uint8_t>& bytes) const
{
    bytes.resize(8192);
    uint32_t size = 0;
    if (!m_message ||
        NetInterface::messageEncode(m_message, bytes.data(), static_cast<uint32_t>(bytes.size()), &size) != NI_OK)
    {
        NetInterface::wipe(bytes.data(), static_cast<uint32_t>(bytes.size()));
        bytes.clear();
        return false;
    }
    bytes.resize(size);
    return true;
}