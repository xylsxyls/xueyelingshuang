template <typename Integer>
Integer NetInterfaceMessage::littleEndian(Integer value)
{
    uint8_t bytes[sizeof(Integer)];
    const uint64_t bits = static_cast<uint64_t>(value);
    for (size_t index = 0; index < sizeof(bytes); ++index)
    {
        bytes[index] = static_cast<uint8_t>(bits >> (index * 8));
    }
    Integer result;
    std::memcpy(&result, bytes, sizeof(result));
    return result;
}