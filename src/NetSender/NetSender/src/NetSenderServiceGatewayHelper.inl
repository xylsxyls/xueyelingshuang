template <typename Integer>
Integer NetSenderServiceGatewayHelper::integerBytes(Integer value)
{
    uint8_t bytes[sizeof(Integer)];
    const uint64_t bits = static_cast<uint64_t>(value);
    for (size_t i = 0; i != sizeof(bytes); ++i)
    {
        bytes[i] = static_cast<uint8_t>(bits >> (8 * i));
    }
    Integer result;
    std::memcpy(&result, bytes, sizeof(result));
    return result;
}