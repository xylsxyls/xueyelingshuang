#include "NetClientGatewayConfiguration.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#ifndef _WIN32
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>
#endif

NetClientGatewayConfiguration::NetClientGatewayConfiguration(const NetClientResourceConfig& resources) :
m_resources(resources),
m_port(5203),
m_runForMs(0),
m_protocol(3)
{
    std::memset(m_device, 0, sizeof(m_device));
}

NetClientGatewayConfiguration::~NetClientGatewayConfiguration()
{
    if (!m_privateKey.empty())
    {
        NetInterface::wipe(reinterpret_cast<uint8_t*>(&m_privateKey[0]), static_cast<uint32_t>(m_privateKey.size()));
    }
}

NetInterfaceTlsOptions NetClientGatewayConfiguration::tlsOptions(bool server) const
{
    NetInterfaceTlsOptions tls = {};
    tls.server = server ? 1 : 0;
    tls.handshakeTimeoutMs = server ? m_resources.m_session.m_localTlsMs : m_resources.m_session.m_remoteTlsMs;
    tls.entropy = CSystem::secureRandomBytesCallback;
    if (server)
    {
        tls.certificate = reinterpret_cast<const uint8_t*>(m_certificate.c_str());
        tls.certificateSize = static_cast<uint32_t>(m_certificate.size() + 1);
        tls.privateKey = reinterpret_cast<const uint8_t*>(m_privateKey.c_str());
        tls.privateKeySize = static_cast<uint32_t>(m_privateKey.size() + 1);
    }
    else
    {
        tls.authority = reinterpret_cast<const uint8_t*>(m_authority.c_str());
        tls.authoritySize = static_cast<uint32_t>(m_authority.size() + 1);
        tls.hostname = m_hostname.c_str();
    }
    return tls;
}

/** 有界十进制解析
@param [in] text 参数
@param [in] maximum 上限
@param [out] value 成功数值
@return 是否成功
*/
static bool ClientGatewayNumber(const std::string& text, uint32_t maximum, uint32_t& value)
{
    if (text.empty() || text.size() > 10 || text.find_first_not_of("0123456789") != std::string::npos)
    {
        return false;
    }
    uint64_t number = 0;
    for (char byte : text)
    {
        number = number * 10 + byte - '0';
    }
    if (number > maximum)
    {
        return false;
    }
    value = static_cast<uint32_t>(number);
    return true;
}

/** 复用系统库有界读取，不复制平台文件接口
@param [in] path UTF8文件
@param [in] maximum 字节上限
@param [out] output 文本/PEM
@return 非空文件读取成功
*/
static bool ReadClientGatewayFile(const std::string& path, uint32_t maximum, std::string& output)
{
    std::vector<uint8_t> bytes(maximum + 1);
    intptr_t file = CSystem::openFileHandle(path.c_str(), 1);
    if (file == -1)
    {
        return false;
    }
    uint32_t size = 0;
    const bool read = CSystem::readFileHandle(file, 0, bytes.data(), maximum + 1, &size);
    const bool closed = CSystem::closeFileHandle(&file);
    /** 作用域结束时擦除捕获的读取缓冲，避免私钥残留
    @param [in] memory 作用域保存的占位地址，仅用于触发清理，不读取其内容
    */
    const auto erase = [&bytes](void* memory)
    {
        NetInterface::wipe(bytes.data(), static_cast<uint32_t>(bytes.size()));
    };
    const std::unique_ptr<void, decltype(erase)> scope(bytes.data(), erase);
    if (!read || !closed || size == 0 || size > maximum)
    {
        return false;
    }
    output.assign(reinterpret_cast<const char*>(bytes.data()), size);
    return true;
}

/** 持久设备号从配置读取，每次连接不重新生成
@param [in] path 32个十六进制字符文件
@param [out] device 16字节设备号
@return 非零有效设备号
*/
static bool ReadClientGatewayDevice(const std::string& path, uint8_t* device)
{
    std::string text;
    if (!ReadClientGatewayFile(path, 34, text))
    {
        return false;
    }
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n'))
    {
        text.pop_back();
    }
    if (text.size() != 32)
    {
        return false;
    }
    uint8_t combined = 0;
    for (uint32_t index = 0; index < 32; ++index)
    {
        const char byte = text[index];
        const uint32_t nibble = byte >= '0' && byte <= '9'   ? byte - '0'
                                : byte >= 'a' && byte <= 'f' ? byte - 'a' + 10
                                : byte >= 'A' && byte <= 'F' ? byte - 'A' + 10
                                                             : 16;
        if (nibble > 15)
        {
            return false;
        }
        device[index / 2] = static_cast<uint8_t>((index % 2 == 0 ? 0 : device[index / 2] << 4) | nibble);
        combined |= device[index / 2];
    }
    return combined != 0;
}

/** 只查询停止标记的目录项；不打开文件或跟随末级链接
@param [in] path 已解析父目录中的绝对 UTF8 路径
@return 0 尚未创建，1 为普通文件，-1 为其他类型或元数据查询失败
*/
int NetClientGatewayConfiguration::stopFileState(const std::string& path)
{
#ifdef _WIN32
    // 停止标记必须是独立的目录项。NTFS 数据流没有独立的文件名，默认流还会引用其宿主文件。
    if (path.find(':', path.find_last_of("/\\") + 1) != std::string::npos)
    {
        return -1;
    }
    const std::wstring wide = CStringManager::Utf8ToUnicode(path);
    const DWORD attributes = GetFileAttributesW(wide.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : -1;
    }
    return (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) == 0 ? 1 : -1;
#else
    struct stat attributes = {};
    if (lstat(path.c_str(), &attributes) != 0)
    {
        return errno == ENOENT ? 0 : -1;
    }
    return S_ISREG(attributes.st_mode) ? 1 : -1;
#endif
}

#ifdef _WIN32
/** 检查叶名是否可能由 Windows 自动分配为 DOS 短名
@param [in] leaf 不含父目录的 UTF-8 文件名
@return 符合无空格 8.3 拼写且主名以波浪号和十进制数字结尾时为 true
*/
static bool ClientDosAliasLeaf(const std::string& leaf)
{
    const size_t dot = leaf.rfind('.');
    const size_t end = dot == std::string::npos ? leaf.size() : dot;
    const size_t tilde = end == 0 ? std::string::npos : leaf.rfind('~', end - 1);
    if (tilde == std::string::npos || tilde == 0 || tilde + 1 >= end || leaf.find('.') != dot)
    {
        return false;
    }
    for (size_t position = tilde + 1; position < end; ++position)
    {
        if (leaf[position] < '0' || leaf[position] > '9')
        {
            return false;
        }
    }
    const std::wstring wide = CStringManager::Utf8ToUnicode(leaf);
    BOOL spaces = FALSE, legal = FALSE;
    return !wide.empty() && CheckNameLegalDOS8Dot3W(wide.c_str(), nullptr, 0, &spaces, &legal) && legal && !spaces;
}
#endif

int NetClientGatewayConfiguration::cacheLeafConflict(const std::string& parent, const std::string& name, const std::string& marker)
{
    if (name == marker)
    {
        return 1;
    }
    if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == std::string::npos &&
        marker.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == std::string::npos &&
        CStringManager::MakeLower(name) != CStringManager::MakeLower(marker))
    {
        return 0;
    }
#ifdef _WIN32
    const std::wstring first = CStringManager::Utf8ToUnicode(name), second = CStringManager::Utf8ToUnicode(marker);
    if (first.empty() || second.empty())
    {
        return -1;
    }
    const int comparison = CompareStringOrdinal(first.c_str(), -1, second.c_str(), -1, TRUE);
    if (comparison != CSTR_EQUAL)
    {
        return comparison == 0 ? -1 : 0;
    }
    // FileCaseSensitiveInfo 在 Windows 10 前不存在，那些系统使用普通 Win32 不区分大小写的查找。
    const std::wstring path = CStringManager::Utf8ToUnicode(parent);
    HANDLE handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return -1;
    }
    DWORD flags = 0;
    const BOOL queried = GetFileInformationByHandleEx(handle, static_cast<FILE_INFO_BY_HANDLE_CLASS>(23), &flags, sizeof(flags));
    const DWORD error = queried ? ERROR_SUCCESS : GetLastError();
    CloseHandle(handle);
    if (queried)
    {
        return (flags & 1U) == 0 ? 1 : 0;
    }
    return error == ERROR_INVALID_PARAMETER || error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION ? 1 : -1;
#else
    // 新目录继承所在卷的名称规则。在其内部查找另一拼写，涵盖大小写及 Unicode 归一化。
    const std::string token = CSystem::uuid(0);
    if (token.empty())
    {
        return -1;
    }
    const std::string scratch = parent + ".gateway-name-" + token;
    const std::string first = scratch + "/" + name;
    const std::string second = scratch + "/" + marker;
    if (mkdir(scratch.c_str(), 0700) != 0)
    {
        return -1;
    }
    int result = -1;
    if (mkdir(first.c_str(), 0700) == 0)
    {
        struct stat known = {}, other = {};
        if (lstat(first.c_str(), &known) == 0)
        {
            if (lstat(second.c_str(), &other) == 0)
            {
                result = known.st_dev == other.st_dev && known.st_ino == other.st_ino ? 1 : 0;
            }
            else if (errno == ENOENT)
            {
                result = 0;
            }
        }
        if (rmdir(first.c_str()) != 0)
        {
            result = -1;
        }
    }
    return rmdir(scratch.c_str()) == 0 ? result : -1;
#endif
}

bool NetClientGatewayConfiguration::cacheMarkerIndependent(const std::string& cache, const std::string& stop)
{
#ifdef _WIN32
    const char* separators = "/\\";
#else
    const char* separators = "/";
#endif
    const size_t first = cache.find_last_of(separators) + 1, second = stop.find_last_of(separators) + 1;
    const std::string parent = cache.substr(0, first);
    const std::string stopParent = stop.substr(0, second);
    if (parent != stopParent)
    {
        const int32_t same = CSystem::compareDirectoryIdentityUtf8(parent, stopParent);
        if (same != 1) { return same == 0; }
    }
    std::string name = cache.substr(first), marker = stop.substr(second);
#ifdef _WIN32
    if (cache.compare(0, 4, "\\\\?\\") != 0)
    {
        name.erase(name.find_last_not_of(" .") + 1);
    }
    if (stop.compare(0, 4, "\\\\?\\") != 0)
    {
        marker.erase(marker.find_last_not_of(" .") + 1);
    }
    // 缓存更新也会创建随机临时项，其短名不能预先确定；已有缓存同样保留此类停止标记。
    if (ClientDosAliasLeaf(marker))
    {
        return false;
    }
#endif
    // 已有缓存与已确认不存在的标记互异；上面的保留规则另行保护随后创建的临时项。
    if (!CSystem::canonicalPathUtf8(cache, true, true).empty())
    {
        return true;
    }
    return cacheLeafConflict(parent, name, marker) == 0;
}

bool NetClientGatewayConfiguration::cachePathIndependent(const std::string& cache, const std::string& stop)
{
#ifdef _WIN32
    // 先核对原路径的文件名，再逐层回退检查待建目录；盘符冒号不是数据流。
    size_t leaf = cache.find_last_of("/\\") + 1;
    if (leaf == 0 && cache.size() >= 2 && cache[1] == ':') { leaf = 2; }
    if (cache.find(':', leaf) != std::string::npos) { return false; }
#endif
    std::string candidate = cache;
    while (!candidate.empty())
    {
        uint32_t error = 0;
        const std::string resolved = CSystem::resolveFilePathUtf8(candidate, false, &error);
        if (!resolved.empty())
        {
            return cacheMarkerIndependent(resolved, stop);
        }
#ifdef _WIN32
        if (error != ERROR_PATH_NOT_FOUND && error != ERROR_FILE_NOT_FOUND)
        {
            return false;
        }
        const char* separators = "/\\";
#else
        if (error != ENOENT)
        {
            return false;
        }
        const char* separators = "/";
#endif
        // 停止标记的父目录已存在，所以只需比较缓存路径中首个待建目录项。
        const size_t separator = candidate.find_last_of(separators);
        if (separator == std::string::npos || separator == 0)
        {
            return false;
        }
        candidate.resize(separator);
        candidate.erase(candidate.find_last_not_of(separators) + 1);
    }
    return false;
}

#ifdef _WIN32
bool NetClientGatewayConfiguration::bindReplayPath(std::string& value)
{
    const bool drive = value.size() >= 2 && value[1] == ':';
    const bool slash = value[0] == '/' || value[0] == '\\';
    if ((slash && value.size() >= 2 && (value[1] == '/' || value[1] == '\\')) ||
        (drive && value.size() >= 3 && (value[2] == '/' || value[2] == '\\')))
    {
        return true;
    }
    // D:name 从 D 盘的工作目录解析；\name 从当前盘的根解析。
    const std::string base = drive ? value.substr(0, 2) + "." : (slash ? "/" : ".");
    const std::string directory = CSystem::canonicalPathUtf8(base, false, true);
    if (directory.empty())
    {
        return false;
    }
    const std::string tail = value.substr(drive ? 2 : (slash ? 1 : 0));
    value = CSystem::joinPath(directory, tail.empty() ? "." : tail);
    return true;
}
#endif

bool NetClientGatewayConfiguration::parseArguments(std::vector<std::string> &arguments, NetClientGatewayConfiguration &configuration,
    std::string &stopFile)
{
    std::map<std::string, std::string> options;
    for (auto &argument : arguments)
    {
        if (CStringManager::Find(argument, '\0') != std::string::npos)
        {
            return false;
        }
        const size_t separator = CStringManager::Find(argument, '=');
        const std::string key = argument.substr(0, separator);
        if (separator == std::string::npos || separator + 1 == argument.size() || options.count(key) != 0 ||
            (key != "--address" && key != "--port" && key != "--hostname" && key != "--authority" && key != "--certificate" &&
                key != "--private-key" && key != "--device-file" && key != "--run-for-ms" && key != "--stop-file" && key != "--protocol" && key != "--cache-file" && key != "--seeds"))
        {
            return false;
        }
        std::string value = argument.substr(separator + 1);
#ifdef _WIN32
        // Guard 及其启动的网关以 EXE 目录为工作目录。首次校验和重启使用同一条绝对路径。
        if (key == "--cache-file" || key == "--stop-file" || key == "--certificate" || key == "--private-key" ||
            key == "--authority" || key == "--device-file")
        {
            if (!bindReplayPath(value))
            {
                return false;
            }
            argument = key + "=" + value;
        }
#endif
        // 使用规范化后的实际参数校验监督快照的重放边界，发生错误时旧 Guard 仍可服务。
        if (argument.size() > 4096) { return false; }
        options[key] = value;
    }
    if (options.count("--protocol") != 0 &&
        (!ClientGatewayNumber(options["--protocol"], 3, configuration.m_protocol) || configuration.m_protocol < 2))
    {
        return false;
    }
    if (options.count("--address") == 0 && configuration.m_protocol != 3)
    {
        return false;
    }
    const bool transparent = configuration.m_protocol == 3;
    if (transparent)
    {
        configuration.m_cachePath = options.count("--cache-file") ? options["--cache-file"] : CSystem::joinPath(CSystem::parentDirectoryUtf8(CSystem::currentExecutablePathUtf8()), "gatewaycache/nodes.cache");
        if (configuration.m_cachePath.size() > kNetGatewayCacheWritablePathBytes)
        {
            return false;
        }
        if (options.count("--seeds") && NetGatewayDiscovery::parseSeeds(options["--seeds"], configuration.m_seeds) != NI_OK)
        {
            return false;
        }
    }
    else if (options.count("--cache-file") || options.count("--seeds"))
    {
        return false;
    }
    if (transparent ? (options.count("--hostname") != 0 || options.count("--authority") != 0 ||
        options.count("--certificate") != 0 || options.count("--private-key") != 0 || options.count("--device-file") != 0)
        : (options.count("--hostname") == 0 || options.count("--authority") == 0 ||
        options.count("--certificate") == 0 || options.count("--private-key") == 0 || options.count("--device-file") == 0))
    {
        return false;
    }
    configuration.m_address = options.count("--address") ? options["--address"] : "175.24.198.162";
    if (!NetInterfaceDirectory::address(configuration.m_address))
    {
        return false;
    }
    if (!transparent)
    {
        configuration.m_hostname = options["--hostname"];
    }
    if (options.count("--port") != 0 && (!ClientGatewayNumber(options["--port"], 65535, configuration.m_port) || configuration.m_port == 0))
    {
        return false;
    }
    if (options.count("--run-for-ms") != 0 && !ClientGatewayNumber(options["--run-for-ms"], 86400000, configuration.m_runForMs))
    {
        return false;
    }
    if (!transparent && (!ReadClientGatewayFile(options["--authority"], 131071, configuration.m_authority) || !ReadClientGatewayFile(options["--certificate"], 131071, configuration.m_certificate) || !ReadClientGatewayFile(options["--private-key"], 32767, configuration.m_privateKey) || !ReadClientGatewayDevice(options["--device-file"], configuration.m_device)))
    {
        return false;
    }
    if (options.count("--stop-file") != 0)
    {
        stopFile = CSystem::resolveFilePathUtf8(options["--stop-file"], false);
        if (stopFile.empty() || stopFileState(stopFile) != 0)
        {
            return false;
        }
        // 文件及自动创建的父目录都必须与停止标记独立，预检不创建目录。
        if (transparent && !cachePathIndependent(configuration.m_cachePath, stopFile))
        {
            return false;
        }
    }
    return true;
}

int32_t NetClientGatewayConfiguration::validateTls() const
{
    if (m_protocol != 2)
    {
        return NI_OK;
    }
    for (const bool server : {true, false})
    {
        const NetInterfaceTlsOptions tls = tlsOptions(server);
        NetInterfaceTlsHandle handle = nullptr;
        const int32_t prepared = NetInterface::tlsCreate(&tls, &handle, nullptr);
        NetInterface::tlsDestroy(handle);
        if (prepared < 0)
        {
            return prepared == NET_INTERFACE_TLS_MEMORY ? NI_NO_MEMORY : NI_INVALID_ARGUMENT;
        }
    }
    return NI_OK;
}