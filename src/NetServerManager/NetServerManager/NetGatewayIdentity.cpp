#include "NetGatewayIdentity.h"
#include "NetGatewayAuthority.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstring>
#include <memory>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#endif

/** 擦除一次加载或落盘的完整身份映像，包含异常退出的路径
@param [in,out] bytes 仅借用缓冲区，其存储由调用栈上的 vector 释放
*/
static void IdentityWipeImage(std::vector<uint8_t>* bytes)
{
    NetInterface::wipe(bytes->data(), static_cast<uint32_t>(bytes->size()));
}

/** 摘要和随机标识的十六进制表示，不处理或输出私钥
@param [in] bytes 公开标识随机字节
@param [in] size 字节数
@return 小写十六进制
*/
static std::string IdentityHex(const uint8_t* bytes, uint32_t size)
{
    const char alphabet[] = "0123456789abcdef";
    std::string value;
    value.reserve(size * 2);
    for (uint32_t index = 0; index < size; ++index)
    {
        value += alphabet[bytes[index] >> 4];
        value += alphabet[bytes[index] & 15];
    }
    return value;
}

/** 读取固定大端长度
@param [in] data 至少4字节
@return uint32长度
*/
static uint32_t IdentityLength(const uint8_t* data)
{
    return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
        (static_cast<uint32_t>(data[2]) << 8) | data[3];
}

/** 写入固定大端长度
@param [in,out] output 头部缓冲
@param [in] offset 写入偏移
@param [in] value 长度
*/
static void IdentityWriteLength(std::vector<uint8_t>& output, uint32_t offset, uint32_t value)
{
    for (uint32_t index = 0; index < 4; ++index)
    {
        output[offset + 3 - index] = static_cast<uint8_t>(value);
        value >>= 8;
    }
}

NetGatewayIdentity::NetGatewayIdentity()
{

}

NetGatewayIdentity::~NetGatewayIdentity()
{
    if (!m_privateKey.empty())
    {
        NetInterface::wipe(reinterpret_cast<uint8_t*>(&m_privateKey[0]), static_cast<uint32_t>(m_privateKey.size()));
    }
}

int32_t NetGatewayIdentity::load(const std::string& path)
{
    // 同一句柄校验普通文件并直接读入受擦除保护的缓冲，多读一个字节识别超限。
    std::vector<uint8_t> bytes(24577);
    std::unique_ptr<std::vector<uint8_t>, decltype(&IdentityWipeImage)> image(&bytes, IdentityWipeImage);
    intptr_t handle = CSystem::openFileHandle(path.c_str(), 1);
    uint32_t count = 0;
    const bool read = handle != -1 && CSystem::readFileHandle(handle, 0, bytes.data(), static_cast<uint32_t>(bytes.size()), &count);
    const bool closed = CSystem::closeFileHandle(&handle);
    if (!read || !closed)
    {
        return NI_INVALID_STATE;
    }
    if (count < 48 || count >= bytes.size() || std::memcmp(bytes.data(), "NGI3", 4) != 0)
    {
        return NI_PROTOCOL_ERROR;
    }
    bytes.resize(count);
    const uint32_t nameSize = IdentityLength(bytes.data() + 4);
    const uint32_t keySize = IdentityLength(bytes.data() + 8);
    const uint32_t certSize = IdentityLength(bytes.data() + 12);
    if (nameSize != 37 || keySize == 0 || keySize > 4096 || certSize == 0 || certSize > 16384 ||
        static_cast<uint64_t>(nameSize) + keySize + certSize + 48 != bytes.size())
    {
        return NI_PROTOCOL_ERROR;
    }
    uint8_t digest[32] = {};
    const uint32_t payloadSize = static_cast<uint32_t>(bytes.size()) - 32;
    const int32_t hashed = NetInterface::sha256(bytes.data(), payloadSize, digest, sizeof(digest));
    if (hashed != NI_OK)
    {
        return hashed == NI_NO_MEMORY ? hashed : NI_INVALID_STATE;
    }
    if (std::memcmp(digest, bytes.data() + payloadSize, sizeof(digest)) != 0)
    {
        return NI_PROTOCOL_ERROR;
    }
    NetGatewayIdentity candidate;
    candidate.m_name.assign(reinterpret_cast<const char*>(bytes.data() + 16), nameSize);
    candidate.m_certificate.assign(reinterpret_cast<const char*>(bytes.data() + 16 + nameSize + keySize), certSize);
    candidate.m_privateKey.assign(reinterpret_cast<const char*>(bytes.data() + 16 + nameSize), keySize);
    const int32_t verified = candidate.m_name.compare(0, 5, "node.") == 0 &&
        candidate.m_name.find_first_not_of("0123456789abcdef", 5) == std::string::npos ?
        NetInterfaceCertificate::verifyPair(candidate.m_certificate, candidate.m_privateKey, candidate.m_name,
            CSystem::secureRandomBytesCallback, nullptr) : NI_PROTOCOL_ERROR;
    if (verified == NI_OK)
    {
        m_name.swap(candidate.m_name);
        m_privateKey.swap(candidate.m_privateKey);
        m_certificate.swap(candidate.m_certificate);
    }
    return verified;
}

std::string NetGatewayIdentity::dataPath(const std::string& directory, const std::string& name)
{
    if (directory.empty())
    {
        return name;
    }
    return directory.back() == '/' ? directory + name : directory + "/" + name;
}

int32_t NetGatewayIdentity::loadOrCreate(const std::string& directory, std::string* remainingTemporary)
try
{
    if (remainingTemporary)
    {
        remainingTemporary->clear();
    }
    if (!m_name.empty())
    {
        return NI_INVALID_STATE;
    }
    if (directory.empty() || CSystem::plainFileUtf8(directory))
    {
        return NI_INVALID_ARGUMENT;
    }
    if (!CSystem::createDirectoriesUtf8(directory))
    {
        return NI_INVALID_STATE;
    }
    const std::string canonical = CSystem::canonicalPathUtf8(directory, true, true);
    if (canonical.empty())
    {
        return NI_INVALID_ARGUMENT;
    }
    const std::string path = dataPath(canonical, "identity.dat");
    const std::wstring wide = CStringManager::Utf8ToUnicode(path);
    if (CSystem::fileExists(wide))
    {
        return load(path);
    }
    uint8_t identity[16] = {};
    uint8_t temporaryId[16] = {};
    if (!CSystem::secureRandomBytes(identity, sizeof(identity)) || !CSystem::secureRandomBytes(temporaryId, sizeof(temporaryId)))
    {
        return NI_INVALID_STATE;
    }
    const std::string name = "node." + IdentityHex(identity, sizeof(identity));
    NetGatewayIdentity candidate;
    std::string& key = candidate.m_privateKey;
    // 生成器只写本模块预留的缓冲；candidate 同时负责异常路径中的私钥擦除。
    key.resize(NET_INTERFACE_IDENTITY_PEM_BYTES);
    std::string request(NET_INTERFACE_IDENTITY_PEM_BYTES, '\0');
    std::string certificate;
    uint32_t keySize = 0, requestSize = 0;
    int32_t result = NetInterface::certificateCreateRequest(reinterpret_cast<const uint8_t*>(name.data()),
        static_cast<uint32_t>(name.size()), CSystem::secureRandomBytesCallback, nullptr,
        reinterpret_cast<uint8_t*>(&key[0]), static_cast<uint32_t>(key.size()), &keySize,
        reinterpret_cast<uint8_t*>(&request[0]), static_cast<uint32_t>(request.size()), &requestSize);
    if (result == NI_OK)
    {
        key.resize(keySize - 1);
        request.resize(requestSize - 1);
        result = NetGatewayAuthority::issueLocalIdentity(name, request, CSystem::secureRandomBytesCallback, nullptr, certificate);
    }
    if (result != NI_OK)
    {
        // 此处生成的是新身份；签发器或熵源失败属于本机启动故障。
        return result == NI_NO_MEMORY ? result : NI_INVALID_STATE;
    }
    if (key.empty() || key.size() > 4096 || certificate.empty() || certificate.size() > 16384)
    {
        return NI_INVALID_STATE;
    }
    std::string temporaryLeaf = "identity.tmp." + IdentityHex(temporaryId, sizeof(temporaryId));
    const std::string temporary = dataPath(canonical, temporaryLeaf);
    const std::wstring temporaryWide = CStringManager::Utf8ToUnicode(temporary);
    std::vector<uint8_t> bytes(16);
    bytes.reserve(48 + name.size() + key.size() + certificate.size());
    std::unique_ptr<std::vector<uint8_t>, decltype(&IdentityWipeImage)> image(&bytes, IdentityWipeImage);
    std::memcpy(bytes.data(), "NGI3", 4);
    IdentityWriteLength(bytes, 4, static_cast<uint32_t>(name.size()));
    IdentityWriteLength(bytes, 8, static_cast<uint32_t>(key.size()));
    IdentityWriteLength(bytes, 12, static_cast<uint32_t>(certificate.size()));
    bytes.insert(bytes.end(), name.begin(), name.end());
    bytes.insert(bytes.end(), key.begin(), key.end());
    bytes.insert(bytes.end(), certificate.begin(), certificate.end());
    uint8_t digest[32] = {};
    result = NetInterface::sha256(bytes.data(), static_cast<uint32_t>(bytes.size()), digest, sizeof(digest));
    bytes.insert(bytes.end(), digest, digest + sizeof(digest));
    std::unique_ptr<FILE, bool (*)(FILE*)> file(CSystem::openPrivateBinaryOutputFile(temporaryWide), CSystem::closeBinaryOutputFile);
    bool installed = false;
    if (file)
    {
        const bool written = result == NI_OK && CSystem::writeBinaryOutputFile(file.get(), bytes.data(), bytes.size()) &&
            CSystem::flushBinaryOutputFile(file.get());
        const bool closed = CSystem::closeBinaryOutputFile(file.release());
        if (written && closed)
        {
            installed = CSystem::installFileIfAbsent(temporaryWide, wide);
        }
        // Windows 成功移动即已回收源。POSIX 排他发布成功后仍可能有待删除的源链接。
#ifdef _WIN32
        if (installed)
        {
            return load(path);
        }
#endif
        uint32_t error = 0;
        if (!CSystem::deleteFile(temporaryWide, &error))
        {
#ifdef _WIN32
            const bool absent = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
#else
            const bool absent = error == ENOENT;
#endif
            if (!absent)
            {
                if (remainingTemporary)
                {
                    remainingTemporary->swap(temporaryLeaf);
                }
                return NI_INVALID_STATE;
            }
        }
    }
    if (!installed && !CSystem::fileExists(wide))
    {
        return NI_INVALID_STATE;
    }
    return load(path);
}
catch (...)
{
    return NI_NO_MEMORY;
}