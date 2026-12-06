#include "AccountCrypto.h"
#include "AccountDatabaseTypes.h"
#include "CSystem/CSystemAPI.h"
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#endif

/** 编码派生字节；输出不包含终止零
@param [in] data 字节
@param [in] size 长度
@return 小写十六进制
*/
static std::string AccountHex(const uint8_t* data, uint32_t size)
{
    const char digits[] = "0123456789abcdef";
    std::string result(size * 2, '0');
    for (uint32_t index = 0; index < size; ++index)
    {
        result[index * 2] = digits[data[index] >> 4];
        result[index * 2 + 1] = digits[data[index] & 15];
    }
    return result;
}

std::string AccountCrypto::randomHex(uint32_t bytes)
{
    uint8_t random[64] = {};
    if (bytes == 0 || bytes > sizeof(random) || CSystem::secureRandomBytesCallback(nullptr, random, bytes) != NI_OK)
    {
        return std::string();
    }
    const std::string result = AccountHex(random, bytes);
    NetInterface::wipe(random, sizeof(random));
    return result;
}

std::string AccountCrypto::digest(const std::string& text)
{
    uint8_t hash[32] = {};
    if (NetInterface::sha256(reinterpret_cast<const uint8_t*>(text.data()), static_cast<uint32_t>(text.size()), hash, sizeof(hash)) != 0)
    {
        return std::string();
    }
    const std::string result = AccountHex(hash, sizeof(hash));
    NetInterface::wipe(hash, sizeof(hash));
    return result;
}

std::string AccountCrypto::password(const std::string& password, const std::string& salt)
{
    if (password.empty() || password.size() > 1024 || salt.size() < 16 || salt.size() > 128)
    {
        return std::string();
    }
    const uint32_t iterations = 100000;
    uint8_t hash[32] = {};
#ifdef _WIN32
    // 系统实现使用相同 SHA256、轮数和原始字节，持久化格式保持一致。
    // 每次调用独占算法句柄，避免共享可变加密状态及热路径上的应用互斥锁。
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    NTSTATUS result = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    if (result == 0)
    {
        result = BCryptDeriveKeyPBKDF2(algorithm,
            reinterpret_cast<PUCHAR>(const_cast<char*>(password.data())), static_cast<ULONG>(password.size()),
            reinterpret_cast<PUCHAR>(const_cast<char*>(salt.data())), static_cast<ULONG>(salt.size()),
            iterations, hash, sizeof(hash), 0);
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
#else
    const int result = NetInterface::pbkdf2Sha256(reinterpret_cast<const uint8_t*>(password.data()), static_cast<uint32_t>(password.size()),
                                                reinterpret_cast<const uint8_t*>(salt.data()), static_cast<uint32_t>(salt.size()),
                                                iterations, hash, sizeof(hash));
#endif
    if (result != 0)
    {
        NetInterface::wipe(hash, sizeof(hash));
        return std::string();
    }
    const std::string encoded = AccountHex(hash, sizeof(hash));
    NetInterface::wipe(hash, sizeof(hash));
    return encoded;
}

bool AccountCrypto::equal(const std::string& left, const std::string& right)
{
    if (left.size() != right.size())
    {
        return false;
    }
    volatile uint8_t difference = 0;
    for (size_t index = 0; index < left.size(); ++index)
    {
        difference |= static_cast<uint8_t>(left[index] ^ right[index]);
    }
    return difference == 0;
}

bool AccountCrypto::isHex(const std::string& text, uint32_t length)
{
    return text.size() == length && text.find_first_not_of("0123456789abcdef") == std::string::npos;
}