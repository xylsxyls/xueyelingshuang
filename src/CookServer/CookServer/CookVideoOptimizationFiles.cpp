#include "CookVideoOptimizationFiles.h"
#include "CSystem/CSystemAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <algorithm>
#include <vector>

std::string CookVideoOptimizationFiles::hex(const uint8_t* bytes)
{
    const char* digits = "0123456789abcdef";
    std::string result(64, '0');
    for (size_t index = 0; index < 32; ++index)
    {
        result[index * 2] = digits[bytes[index] >> 4];
        result[index * 2 + 1] = digits[bytes[index] & 15];
    }
    return result;
}

std::string CookVideoOptimizationFiles::hash(const std::string& value)
{
    uint8_t digest[32];
    if (value.size() > 16384 || NetInterface::sha256(reinterpret_cast<const uint8_t*>(value.data()),
        static_cast<uint32_t>(value.size()), digest, sizeof(digest)) != NI_OK)
    {
        return "";
    }
    return hex(digest);
}

bool CookVideoOptimizationFiles::hashFile(const std::string& path, uint64_t expected, const std::atomic<bool>& exit, std::string& digest)
{
    std::vector<uint8_t> buffer(65536);
    intptr_t file = CSystem::openFileHandle(path.c_str(), 1);
    NetInterfaceHashHandle hash = nullptr;
    bool success = file != -1 && NetInterface::hashCreate(&hash) == NI_OK;
    uint64_t offset = 0;
    while (success && offset < expected && !exit.load())
    {
        const uint32_t amount = static_cast<uint32_t>((std::min<uint64_t>)(buffer.size(), expected - offset));
        uint32_t received = 0;
        success = CSystem::readFileHandle(file, offset, buffer.data(), amount, &received) && received == amount &&
            NetInterface::hashUpdate(hash, buffer.data(), amount) == NI_OK;
        offset += received;
    }
    uint8_t result[32];
    success = success && !exit.load() && offset == expected && NetInterface::hashFinish(hash, result, sizeof(result)) == NI_OK;
    NetInterface::hashDestroy(hash);
    CSystem::closeFileHandle(&file);
    if (success)
    {
        digest = hex(result);
    }
    return success;
}