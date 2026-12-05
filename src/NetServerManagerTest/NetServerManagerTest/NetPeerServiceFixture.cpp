#include "NetServerFixtureIssue.h"
#include "NetInterface/NetInterfaceAPI.h"
#if defined(_WIN32)
#include <Windows.h>
#include <bcrypt.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif
#include <cstdio>
#include <string>

/** 为隔离测试叶身份提供系统熵，不接受可预测测试随机源
@param [in] context 未使用
@param [out] output 至少容纳 size 字节的缓冲区，size 为零时可空
@param [in] size 所需随机字节数，零字节无需打开系统熵源
@return 成功为 NI_OK，非零长度配空指针为 NI_INVALID_ARGUMENT，熵源失败为 NI_INVALID_STATE
*/
static int32_t FixtureEntropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    if (size == 0)
    {
        return NI_OK;
    }
    if (output == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
#if defined(_WIN32)
    return BCryptGenRandom(nullptr, output, size, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0 ? NI_OK : NI_INVALID_STATE;
#else
    const int descriptor = ::open("/dev/urandom", O_RDONLY);
    if (descriptor < 0)
    {
        return NI_INVALID_STATE;
    }
    uint32_t offset = 0;
    while (offset < size)
    {
        const uint32_t remaining = size - offset;
        const size_t request = remaining < 32768 ? remaining : 32768;
        const ssize_t received = ::read(descriptor, output + offset, request);
        if (received < 0 && errno == EINTR)
        {
            continue;
        }
        if (received <= 0)
        {
            ::close(descriptor);
            NetInterface::wipe(output, size);
            return NI_INVALID_STATE;
        }
        offset += static_cast<uint32_t>(received);
    }
    ::close(descriptor);
    return NI_OK;
#endif
}

#if defined(_WIN32)
typedef wchar_t FixturePathChar;
#else
typedef char FixturePathChar;
#endif

/** 删除本次创建的单个叶输出文件
@param [in] path 与创建时相同的本机路径
*/
static void RemoveFixtureFile(const FixturePathChar* path)
{
#if defined(_WIN32)
    _wremove(path);
#else
    std::remove(path);
#endif
}

/** 排他创建隔离测试文件，已有路径由原所有者保留
@param [in] path 新文件路径，POSIX 权限仅限创建用户读写
@return 新建的二进制写入流，失败为空
*/
static FILE* CreateFixtureFile(const FixturePathChar* path)
{
#if defined(_WIN32)
    int descriptor = -1;
    if (_wsopen_s(&descriptor, path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _SH_DENYRW, _S_IREAD | _S_IWRITE) != 0)
    {
        return nullptr;
    }
    FILE* file = _fdopen(descriptor, "wb");
    if (file == nullptr)
    {
        _close(descriptor);
        RemoveFixtureFile(path);
    }
#else
    const int descriptor = ::open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (descriptor < 0)
    {
        return nullptr;
    }
    FILE* file = ::fdopen(descriptor, "wb");
    if (file == nullptr)
    {
        ::close(descriptor);
        RemoveFixtureFile(path);
    }
#endif
    return file;
}

/** 两个目标均排他创建后才写入，写入或关闭失败时回收本次新建的文件
@param [in] certificatePath,keyPath 调用方指定的两条新路径
@param [in] certificate,key 测试叶证书及其私钥，只借用到返回
@return 两份输出均写入并关闭成功时为 true
*/
static bool WriteFixturePair(const FixturePathChar* certificatePath, const FixturePathChar* keyPath, const std::string& certificate,
    const std::string& key)
{
    FILE* certificateFile = CreateFixtureFile(certificatePath);
    if (certificateFile == nullptr)
    {
        return false;
    }
    FILE* keyFile = CreateFixtureFile(keyPath);
    const bool keyCreated = keyFile != nullptr;
    bool complete = keyCreated &&
        std::fwrite(certificate.data(), 1, certificate.size(), certificateFile) == certificate.size() &&
        std::fwrite(key.data(), 1, key.size(), keyFile) == key.size();
    if (std::fclose(certificateFile) != 0)
    {
        complete = false;
    }
    if (keyCreated && std::fclose(keyFile) != 0)
    {
        complete = false;
    }
    if (!complete)
    {
        RemoveFixtureFile(certificatePath);
        if (keyCreated)
        {
            RemoveFixtureFile(keyPath);
        }
    }
    return complete;
}

/** 原生可选素材工具，仅为隔离 service.7 测试签发叶身份
@param [in] argc 须为 3
@param [in] argv 程序、叶证书路径、叶私钥路径；输出路径只能用于隔离测试
@return 成功为0，失败为1，参数错误为2
*/
#if defined(_WIN32)
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    if (argc != 3)
    {
        std::fputs("NetPeerServiceFixture <test-certificate.pem> <test-private-key.pem>\n", stderr);
        return 2;
    }

    std::string key;
    int result = 1;
    try
    {
        const uint8_t name[] = "service.7";
        key.resize(NET_INTERFACE_IDENTITY_PEM_BYTES);
        std::string request(NET_INTERFACE_IDENTITY_PEM_BYTES, '\0'), certificate;
        uint32_t keySize = 0, requestSize = 0;
        if (NetInterface::certificateCreateRequest(name, sizeof(name) - 1, FixtureEntropy, nullptr,
            reinterpret_cast<uint8_t*>(&key[0]), static_cast<uint32_t>(key.size()), &keySize,
            reinterpret_cast<uint8_t*>(&request[0]), static_cast<uint32_t>(request.size()), &requestSize) == NI_OK)
        {
            key.resize(keySize - 1);
            request.resize(requestSize - 1);
            if (NetServerFixtureIssue::issue("service.7", request, FixtureEntropy, nullptr, certificate) &&
                WriteFixturePair(argv[1], argv[2], certificate, key))
            {
                result = 0;
            }
        }
    }
    catch (...)
    {
        result = 1;
    }
    if (!key.empty())
    {
        NetInterface::wipe(reinterpret_cast<uint8_t*>(&key[0]), static_cast<uint32_t>(key.size()));
    }

    return result;
}