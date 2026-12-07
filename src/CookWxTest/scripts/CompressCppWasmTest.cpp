#include "Compress/CompressAPI.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static int checks = 0;

static void check(bool result, const char* message)
{
    ++checks;
    if (!result)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

int main()
{
    const uint32_t lengths[] = {0, 1, 4096, 131072};
    uint32_t random = 123456789;
    for (int pattern = 0; pattern < 2; ++pattern)
    {
        for (size_t index = 0; index < sizeof(lengths) / sizeof(lengths[0]); ++index)
        {
            const uint32_t length = lengths[index];
            std::vector<uint8_t> input(length + 1), plain(length + 1);
            for (uint32_t i = 0; i < length; ++i)
            {
                random ^= random << 13;
                random ^= random >> 17;
                random ^= random << 5;
                input[i] = pattern == 0 ? 'A' : static_cast<uint8_t>(random);
            }
            const uint32_t capacity = Compress::rawCompressBound(length);
            check(capacity >= length && capacity != 0, "raw bound");
            std::vector<uint8_t> packed(capacity + 1);
            for (int level = 0; level <= 9; ++level)
            {
                uint32_t size = capacity;
                check(Compress::rawCompress(&packed[0], size, &input[0], length, level) == COMPRESS_OK, "C++ compression");
                uint32_t actual = length, consumed = size;
                check(Compress::rawUncompress(&plain[0], actual, &packed[0], consumed) == COMPRESS_OK, "C++ decompression");
                check(actual == length && consumed == size && std::memcmp(&plain[0], &input[0], length) == 0, "round-trip bytes and lengths");
            }
        }
    }
    uint8_t input[128], packed[256], output[128];
    std::memset(input, 'A', sizeof(input));
    uint32_t size = sizeof(packed);
    check(Compress::rawCompressBound(UINT32_MAX) == 0, "overflow bound");
    check(Compress::rawCompress(packed, size, input, sizeof(input), 10) == COMPRESS_INVALID_ARGUMENT && size == 0, "invalid level");
    size = sizeof(packed);
    check(Compress::rawCompress(packed, size, nullptr, 1) == COMPRESS_INVALID_ARGUMENT && size == 0, "null source");
    size = sizeof(packed);
    check(Compress::rawCompress(nullptr, size, input, 1) == COMPRESS_INVALID_ARGUMENT && size == 0, "null output");
    size = 1;
    check(Compress::rawCompress(packed, size, input, sizeof(input)) == COMPRESS_BUFFER_TOO_SMALL && size == 0, "small compression buffer");
    size = sizeof(packed);
    check(Compress::rawCompress(packed, size, input, sizeof(input)) == COMPRESS_OK, "valid stream for negative cases");
    const uint32_t packedSize = size;
    uint32_t actual = sizeof(output), consumed = packedSize + 1;
    packed[packedSize] = 42;
    check(Compress::rawUncompress(output, actual, packed, consumed) == COMPRESS_OK && consumed == packedSize, "trailing bytes reported to C++ caller");
    actual = 1;
    consumed = packedSize;
    check(Compress::rawUncompress(output, actual, packed, consumed) == COMPRESS_BUFFER_TOO_SMALL && actual == 0 && consumed == 0, "small decompression buffer");
    actual = sizeof(output);
    consumed = packedSize - 1;
    check(Compress::rawUncompress(output, actual, packed, consumed) == COMPRESS_DATA_ERROR && actual == 0 && consumed == 0, "truncated stream");
    packed[0] ^= 255;
    actual = sizeof(output);
    consumed = packedSize;
    check(Compress::rawUncompress(output, actual, packed, consumed) == COMPRESS_DATA_ERROR && actual == 0 && consumed == 0, "corrupt stream");
    // 旧版zlib数据和独立构造的Zstandard原始块分别验证格式切换。
    const uint8_t known[] = {0x78, 0x9c, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x07, 0x00, 0x06, 0x2c, 0x02, 0x15};
    actual = sizeof(output);
    consumed = sizeof(known);
    check(Compress::rawUncompress(output, actual, known, consumed) == COMPRESS_DATA_ERROR && actual == 0 && consumed == 0, "old zlib format rejected");
    const uint8_t frame[] = {0x28, 0xb5, 0x2f, 0xfd, 0x20, 0x05, 0x29, 0x00, 0x00, 'h', 'e', 'l', 'l', 'o'};
    actual = sizeof(output);
    consumed = sizeof(frame);
    check(Compress::rawUncompress(output, actual, frame, consumed) == COMPRESS_OK &&
        actual == 5 && consumed == sizeof(frame) && std::memcmp(output, "hello", 5) == 0, "independent Zstandard frame");
    const std::string text("a\0b\0c", 5);
    std::string legacy = Compress::compress(text);
    check(Compress::uncompressBound(legacy.data()) == text.size(), "historical four-byte length header");
    check(Compress::uncompress(legacy) == text, "historical binary string round-trip");
    std::string alias = text;
    Compress::compress(alias, alias);
    Compress::uncompress(alias, alias);
    check(alias == text, "aliased string input/output");
    legacy.push_back('x');
    check(Compress::uncompress(legacy).empty(), "historical format rejects trailing bytes");
    check(Compress::compress(std::string()).empty(), "historical empty string");
    std::printf("{\"checks\":%d,\"bits\":%d}\n", checks, static_cast<int>(sizeof(void*) * 8));
    return 0;
}