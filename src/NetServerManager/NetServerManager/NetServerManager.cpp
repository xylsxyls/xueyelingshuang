#include "NetServerManager.h"
#include "NetGatewayTask.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetWork/NetWorkAPI.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#include "CSystem/CSystemAPI.h"
// 原生文件后端由NetWork正式宿主入口配置。
#include "NetGatewayIdentity.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <cstdio>
#include <csignal>
#include <map>
#include <sstream>
#include <vector>
#ifdef _WIN32
#include "CDump/CDumpAPI.h"
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#else
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>
#endif

// 信号可送达工作线程；处理器只写始终无锁的停止位，由监督线程回收资源。
#if ATOMIC_BOOL_LOCK_FREE != 2
#error NetServerManager requires an always lock-free atomic bool for signal handling
#endif
static std::atomic<bool> g_gatewaySignal(false);

#ifdef _WIN32

/** 系统回调仅置停止标志
@param [in] event 控制台事件
@return 是否接纳停止
*/
static BOOL WINAPI GatewayConsoleSignal(DWORD event)
{
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_CLOSE_EVENT || event == CTRL_SHUTDOWN_EVENT ||
        event == CTRL_LOGOFF_EVENT)
    {
        g_gatewaySignal.store(true, std::memory_order_relaxed);
        return TRUE;
    }
    return FALSE;
}

#endif

/** 标准信号处理只写标准信号标志
@param [in] signal 信号
*/
static void GatewaySignal(int signal)
{
    (void)signal;
    g_gatewaySignal.store(true, std::memory_order_relaxed);
}

/** 固定数据目录的绝对位置，存在的祖先按真实路径解析，缺失部分保留供首次运行创建
@param [in] path 用户指定的 UTF8 目录
@return 规范绝对路径；无法绑定到现存祖先时为空
*/
static std::string GatewayDataDirectory(const std::string& path)
{
#ifdef _WIN32
    if (path.compare(0, 4, "\\\\?\\") == 0)
    {
        // 扩展路径会保留普通 Win32 路径可能丢失的尾点、空格等。先确认现存祖先可按普通路径重新打开。
        if (path.size() > 4096 || path.find('/') != std::string::npos || path.find('\0') != std::string::npos)
        {
            return "";
        }
        std::string ancestor = path;
        std::vector<std::string> missing;
        for (;;)
        {
            const std::string actual = CSystem::canonicalPathUtf8(ancestor, true, true);
            if (!actual.empty())
            {
                if (CSystem::canonicalPathUtf8(actual, true, true) != actual)
                {
                    return "";
                }
                std::string directory = actual;
                for (auto item = missing.rbegin(); item != missing.rend(); ++item)
                {
                    directory = NetGatewayIdentity::dataPath(directory, *item);
                    if (CSystem::canonicalPathUtf8(directory, false, true) != directory)
                    {
                        return "";
                    }
                }
                return directory;
            }
            const std::wstring wide = CStringManager::Utf8ToUnicode(ancestor);
            if (wide.empty() || GetFileAttributesW(wide.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                return "";
            }
            const DWORD error = GetLastError();
            const size_t slash = ancestor.rfind('\\');
            if ((error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) || slash <= 3)
            {
                return "";
            }
            const std::string leaf = ancestor.substr(slash + 1);
            if (!leaf.empty())
            {
                if (leaf.back() == '.' || leaf.back() == ' ' || leaf.find_first_of("<>:\"|?*") != std::string::npos)
                {
                    return "";
                }
                missing.push_back(leaf);
            }
            // 保留盘符根的最后一个反斜杠。
            const size_t keep = slash == 6 && ancestor[5] == ':' ? slash + 1 : slash;
            if (keep >= ancestor.size())
            {
                return "";
            }
            ancestor.resize(keep);
        }
    }
#endif
    std::string resolved = CSystem::canonicalPathUtf8(path, true, true);
    if (!resolved.empty())
    {
        return resolved;
    }
#ifdef _WIN32
    std::string ancestor = CSystem::canonicalPathUtf8(path, false, true);
    std::string tail;
    while (!ancestor.empty())
    {
        const size_t separator = ancestor.rfind('/');
        if (separator == std::string::npos || separator + 1 == ancestor.size())
        {
            return "";
        }
        tail.insert(0, ancestor.substr(separator));
        size_t parent = separator;
        if (separator == 0)
        {
            parent = 1;
        }
        if (separator == 2 && ancestor[1] == ':')
        {
            parent = 3;
        }
        ancestor.resize(parent);
        resolved = CSystem::canonicalPathUtf8(ancestor, true, true);
        if (!resolved.empty())
        {
            return NetGatewayIdentity::dataPath(resolved, tail.substr(1));
        }
    }
    return "";
#else
    // 未创建的末级使 realpath 整体失败。逐段绑定现存目录后才处理 ..，以保留符号链接的真实父项。
    const std::string absolute = CSystem::absolutePath(path);
    if (absolute.empty() || absolute.size() > 4096)
    {
        return "";
    }
    resolved = "/";
    size_t begin = 1;
    while (begin < absolute.size())
    {
        const size_t end = absolute.find('/', begin);
        const std::string part = absolute.substr(begin, end == std::string::npos ? end : end - begin);
        if (part == "..")
        {
            const size_t slash = resolved.rfind('/');
            resolved.resize(slash == 0 ? 1 : slash);
        }
        else if (!part.empty() && part != ".")
        {
            const std::string child = NetGatewayIdentity::dataPath(resolved, part);
            struct stat entry = {};
            if (lstat(child.c_str(), &entry) == 0)
            {
                // 非末级必须是目录；遇到悬空链接或不可读取的真实祖先时拒绝绑定。
                resolved = CSystem::canonicalPathUtf8(end == std::string::npos ? child : child + "/", true, true);
                if (resolved.empty())
                {
                    return "";
                }
            }
            else if (errno == ENOENT)
            {
                resolved = child;
            }
            else
            {
                return "";
            }
        }
        if (end == std::string::npos)
        {
            break;
        }
        begin = end + 1;
    }
    return resolved;
#endif
}

/** 核对同一父目录中两个尚不存在的叶名；已存在的目标与已确认不存在的标记互异
@param [in] parent 已存在的父目录
@param [in] name 将创建的身份目录分量或固定文件名
@param [in] marker 停止标记末级名称
@return 1 名称冲突，0 独立；-1 无法确认
*/
static int GatewayLeafConflict(const std::string& parent, std::string name, std::string marker)
{
#ifdef _WIN32
    // 普通 Win32 路径将叶名尾部的点和空格视为别名。
    name.erase(name.find_last_not_of(" .") + 1);
    marker.erase(marker.find_last_not_of(" .") + 1);
#endif
    if (name == marker)
    {
        return 1;
    }
    const std::string target = NetGatewayIdentity::dataPath(parent, name);
    if (!CSystem::canonicalPathUtf8(target, true, true).empty())
    {
        return 0;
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
    const std::string scratch = NetGatewayIdentity::dataPath(parent, ".gateway-name-" + token);
    const std::string first = NetGatewayIdentity::dataPath(scratch, name);
    const std::string second = NetGatewayIdentity::dataPath(scratch, marker);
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

#ifdef _WIN32
/** 检查停止标记的叶名是否可能是 Windows 自动分配的 DOS 短名
@param [in] leaf UTF-8 叶名，不含父目录
@return 符合无空格的 8.3 拼写且主名最后一个波浪号后为十进制数字时为 true
*/
static bool GatewayDosAliasLeaf(const std::string& leaf)
{
    const size_t dot = leaf.rfind('.');
    const size_t end = dot == std::string::npos ? leaf.size() : dot;
    const size_t tilde = end == 0 ? std::string::npos : leaf.rfind('~', end - 1);
    if (tilde == std::string::npos || tilde == 0 || tilde + 1 >= end || leaf.find('.') != dot)
    {
        return false;
    }
    for (size_t pos = tilde + 1; pos < end; ++pos)
    {
        if (leaf[pos] < '0' || leaf[pos] > '9')
        {
            return false;
        }
    }
    const std::wstring wide = CStringManager::Utf8ToUnicode(leaf);
    BOOL spaces = FALSE, legal = FALSE;
    return !wide.empty() && CheckNameLegalDOS8Dot3W(wide.c_str(), nullptr, 0, &spaces, &legal) && legal && !spaces;
}

/** 创建或复用身份目录分量，按实际分配的短名检查停止标记是否指向该目录
@param [in] parent 已存在的父目录绝对路径
@param [in] child 该父目录下将用作身份目录的单个叶名
@param [in] marker 已绑定到同一父目录的停止标记绝对路径
@return 0 表示未发现冲突，保留目录供初始化使用。1 表示冲突，本次创建的空目录已移除。创建或回滚失败返回 -1
*/
static int GatewayBindStopDirectory(const std::string& parent, const std::string& child, const std::string& marker)
{
    const std::string target = NetGatewayIdentity::dataPath(parent, child);
    const std::wstring wide = CStringManager::Utf8ToUnicode(target);
    const bool created = CreateDirectoryW(wide.c_str(), nullptr) != FALSE;
    if (!created && GetLastError() != ERROR_ALREADY_EXISTS)
    {
        return -1;
    }
    const int32_t markerState = CSystem::pathEntryStateUtf8(marker);
    const int32_t same = markerState == 1 ? CSystem::compareDirectoryIdentityUtf8(target, marker) : markerState;
    if (same == 0) { return 0; }
    if (created && !RemoveDirectoryW(wide.c_str()))
    {
        return -1;
    }
    return same;
}
#endif

/** 核对停止标记不会与管理器将创建的目录、身份或缓存占用同一路径
@param [in] stop 已解析父目录的标记路径，空表示未启用
@param [in] directory 已绑定祖先、尚可不存在的身份目录
@param [in] bindShortDirectory Windows 启动者在签发前按真实目录核对短名
@return 1 路径冲突，0 独立，-1 无法核实
*/
static int GatewayStopPathConflicts(const std::string& stop, const std::string& directory, bool bindShortDirectory = false)
{
#ifndef _WIN32
    (void)bindShortDirectory;
#endif
    if (stop.empty())
    {
        return 0;
    }
    const std::string marker = GatewayDataDirectory(stop);
    const size_t slash = marker.rfind('/');
    if (slash == std::string::npos)
    {
        return -1;
    }
    const std::string parent = GatewayDataDirectory(marker.substr(0, slash + 1));
    if (parent.empty())
    {
        return -1;
    }
    const std::string leaf = marker.substr(slash + 1);
    std::string data = directory, child;
    while (CSystem::canonicalPathUtf8(data, true, true).empty())
    {
        const size_t end = data.rfind('/');
        if (end == std::string::npos || end + 1 == data.size())
        {
            return -1;
        }
        child = data.substr(end + 1);
        data.resize(end == 0 ? 1 : end);
#ifdef _WIN32
        if (end == 2 && data[1] == ':')
        {
            data += '/';
        }
#endif
    }
    if (data != parent)
    {
        const int32_t same = CSystem::compareDirectoryIdentityUtf8(data, parent);
        if (same != 1) { return same; }
    }
    if (!child.empty())
    {
#ifdef _WIN32
        if (bindShortDirectory && GatewayDosAliasLeaf(leaf))
        {
            return GatewayBindStopDirectory(parent, child, marker);
        }
#endif
        return GatewayLeafConflict(parent, child, leaf);
    }
#ifdef _WIN32
    // 身份及异步缓存临时文件的短名前缀和扩展名无法预知，只在同一身份目录保留所有短名形式。
    if (GatewayDosAliasLeaf(leaf))
    {
        return 1;
    }
#endif
    const int identity = GatewayLeafConflict(parent, "identity.dat", leaf);
    return identity != 0 ? identity : GatewayLeafConflict(parent, "nodes.cache", leaf);
}

/** 只查询停止标记的目录项；不打开文件或跟随末级链接
@param [in] path 已解析父目录中的绝对 UTF8 路径
@return 0 尚未创建，1 为普通文件，-1 为其他类型或元数据查询失败
*/
static int GatewayStopFileState(const std::string& path)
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

/** 通过普通文件句柄有界读取配置，拒绝特殊文件；临时私密字节在离开前擦除
@param [in] path UTF8 配置文件路径
@param [in] maximum 允许读取的最大字节数
@param [out] output 文件字节，失败保持原值
@return 成功读取并关闭返回 true
*/
static bool ReadGatewayFile(const std::string& path, uint32_t maximum, std::string& output)
{
    std::vector<uint8_t> bytes(maximum + 1);
    intptr_t handle = CSystem::openFileHandle(path.c_str(), 1);
    if (handle == -1)
    {
        return false;
    }
    uint32_t size = 0;
    const bool read = CSystem::readFileHandle(handle, 0, bytes.data(), maximum + 1, &size);
    const bool closed = CSystem::closeFileHandle(&handle);
    const bool valid = read && closed && size != 0 && size <= maximum;
    try
    {
        if (valid)
        {
            output.assign(reinterpret_cast<const char*>(bytes.data()), size);
        }
    }
    catch (...)
    {
        NetInterface::wipe(bytes.data(), maximum + 1);
        throw;
    }
    NetInterface::wipe(bytes.data(), maximum + 1);
    return valid;
}

/** 严格十进制解析，不允许符号、溢出及垃圾
@param [in] text 参数
@param [in] maximum 上限
@param [out] output 成功无符号值
@return 是否合法
*/
static bool GatewayNumber(const std::string& text, uint32_t maximum, uint32_t& output)
{
    if (text.empty() || text.size() > 10 || text.find_first_not_of("0123456789") != std::string::npos)
    {
        return false;
    }
    uint64_t value = 0;
    for (char character : text)
    {
        value = value * 10 + static_cast<uint32_t>(character - '0');
    }
    if (value > maximum)
    {
        return false;
    }
    output = static_cast<uint32_t>(value);
    return true;
}

/** 擦除在内存中解析的原始服务凭据文本，调用后仍由原对象释放字符串
@param [in,out] text 非空字符串对象的地址
*/
static void WipeGatewayText(std::string* text)
{
    if (!text->empty())
    {
        NetInterface::wipe(reinterpret_cast<uint8_t*>(&(*text)[0]), static_cast<uint32_t>(text->size()));
    }
}

/** 从同一份有界内存解析产品服务凭据，失败时保留原有输出
@param [in] bytes 调用期间借用的完整配置文本
@param [out] output 成功得到1至32项
@return 文本语法、凭据和唯一性均满足要求时返回true
*/
static bool ParseGatewayServices(const std::string& bytes, std::vector<NetGatewayServiceCredential>& output)
{
    std::vector<NetGatewayServiceCredential> result;
    std::map<uint32_t, bool> seen;
    for (size_t cursor = 0; cursor < bytes.size(); )
    {
        const size_t begin = cursor;
        size_t end = CStringManager::Find(bytes, '\n', begin);
        if (end == std::string::npos)
        {
            end = bytes.size();
        }
        cursor = end + 1;
        if (end > begin && bytes[end - 1] == '\r')
        {
            --end;
        }
        if (begin == end || bytes[begin] == '#')
        {
            continue;
        }
        if (end - begin < 66 || end - begin > 75 || bytes[end - 65] != '=' || result.size() >= 32)
        {
            return false;
        }
        NetGatewayServiceCredential credential = {};
        const size_t separator = end - 65;
        if (!GatewayNumber(bytes.substr(begin, separator - begin), UINT32_MAX, credential.m_product))
        {
            return false;
        }
        if (!seen.insert(std::make_pair(credential.m_product, true)).second)
        {
            return false;
        }
        for (uint32_t index = 0; index < 64; ++index)
        {
            const char byte = bytes[separator + 1 + index];
            const uint32_t nibble = byte >= '0' && byte <= '9'   ? byte - '0'
                                    : byte >= 'a' && byte <= 'f' ? byte - 'a' + 10
                                    : byte >= 'A' && byte <= 'F' ? byte - 'A' + 10
                                                                 : 16;
            if (nibble == 16)
            {
                return false;
            }
            credential.m_secret[index / 2] = static_cast<uint8_t>(credential.m_secret[index / 2] << 4 | nibble);
        }
        if (NetInterfaceService::hello(credential.m_secret, 32, nullptr, 0) != NI_BUFFER_TOO_SMALL)
        {
            return false;
        }
        result.push_back(credential);
    }
    if (result.empty())
    {
        return false;
    }
    output.swap(result);
    return true;
}

/** 从普通文件加载产品服务凭据，退出时擦除原始文本
@param [in] path UTF8配置路径
@param [out] output 成功时替换为完整的服务凭据列表
@return 文件读取及解析均成功时返回true
*/
static bool ReadGatewayServices(const std::string& path, std::vector<NetGatewayServiceCredential>& output)
{
    std::string bytes;
    const std::unique_ptr<std::string, decltype(&WipeGatewayText)> cleanup(&bytes, WipeGatewayText);
    return ReadGatewayFile(path, 8192, bytes) && ParseGatewayServices(bytes, output);
}

/** 加载节点身份并接管其私钥，区分现有配置损坏和可重试的启动故障
@param [in,out] configuration 输入身份目录，成功后取得名称、证书和私钥
@return 0成功，1为系统或签发故障，2为不合要求的目录或身份文件
*/
static int LoadGatewayIdentity(NetGatewayConfiguration& configuration)
{
    NetGatewayIdentity identity;
    std::string remainingTemporary;
    const int32_t status = identity.loadOrCreate(configuration.m_identityDirectory, &remainingTemporary);
    if (!remainingTemporary.empty())
    {
        const std::string message = "Cannot remove gateway temporary identity file: " + remainingTemporary + "\n";
        CSystem::writeTextOutput(message.c_str(), stderr);
        return 1;
    }
    if (status == NI_INVALID_ARGUMENT || status == NI_PROTOCOL_ERROR)
    {
        CSystem::writeTextOutput("Invalid gateway identity directory or identity.dat; existing identity was preserved\n", stderr);
        return 2;
    }
    if (status != NI_OK)
    {
        CSystem::writeTextOutput("Cannot read, create or install gateway identity.dat\n", stderr);
        return 1;
    }
    configuration.m_certificate.swap(identity.m_certificate);
    configuration.m_privateKey.swap(identity.m_privateKey);
    configuration.m_nodeName.swap(identity.m_name);
    return 0;
}

/** 将 LibuvTcp 接入进程的通用宿主表
@param [in] listen,connect 同步监听及拨号入口
@return NI_OK或错误码
*/
static int32_t RegisterGatewayHost(decltype(NetHostFunctions::listen) listen, decltype(NetHostFunctions::connect) connect)
{
    NetHostFunctions functions = {};
    functions.structSize = sizeof(functions);
    functions.version = 1;
    functions.create = LibuvTcp::hostCreate;
    functions.listen = listen;
    functions.connect = connect;
    functions.poll = LibuvTcp::hostPoll;
    functions.write = LibuvTcp::post;
    functions.pauseRead = LibuvTcp::hostPauseRead;
    functions.close = LibuvTcp::hostClose;
    functions.shutdown = LibuvTcp::hostShutdown;
    functions.destroy = LibuvTcp::hostDestroy;
    functions.localPort = LibuvTcp::hostLocalPort;
    functions.peerCount = LibuvTcp::hostPeerCount;
    functions.entropy = CSystem::secureRandomBytesCallback;
    functions.execution.create = LibuvTcp::hostLoopCreate;
    functions.execution.exchange = LibuvTcp::hostLoopExchange;
    functions.execution.begin = LibuvTcp::hostLoopBegin;
    functions.execution.wait = LibuvTcp::hostLoopWait;
    functions.execution.wake = LibuvTcp::hostLoopWake;
    functions.execution.destroy = LibuvTcp::hostLoopDestroy;
    const int32_t configured = NetWork::configureHost(functions, nullptr, 16U * 1024U * 1024U);
    return configured == NI_OK ? NetExecution::configure(functions.execution) : configured;
}

int32_t NetServerManager::configureHost()
{
    if (m_hostConfigured)
    {
        return NI_OK;
    }
    const int32_t result = RegisterGatewayHost(listenHost, connectHost);
    m_hostConfigured = result == NI_OK;
    return result;
}

NetServerManager::NetServerManager() :
m_stop(false),
m_hostConfigured(false),
m_initialized(false),
m_running(false),
m_completed(false),
m_lifecycleFailed(false),
m_leaseReady(false),
m_runForMs(0),
m_lifecyclePollMs(0),
m_thread(0),
m_previousInterrupt(),
m_previousTerminate(),
m_interruptInstalled(false),
m_terminateInstalled(false),
m_platformSignalInstalled(false)
{

}

NetServerManager::~NetServerManager()
{
    uninit();
}

NetServerManager& NetServerManager::instance()
{
    // 先构造任务管理器，保证本管理对象析构兜底时任务管理器仍然存在；此处不创建线程。
    CTaskThreadManager::instance();
    static NetServerManager s_manager;
    return s_manager;
}

int32_t NetServerManager::configure(const NetServerResourceConfig& config)
{
    if (m_initialized || m_running || m_task || m_thread != 0 || !m_lease.isClosed() ||
        m_interruptInstalled || m_terminateInstalled || m_platformSignalInstalled)
    {
        return NI_INVALID_STATE;
    }
    try
    {
        if (!config.valid())
        {
            return NI_INVALID_ARGUMENT;
        }
        if (!config.m_listenHostPools.m_enabled || !config.m_dialHostPools.m_enabled)
        {
            const int32_t common = config.m_hostPools.validate();
            if (common != NI_OK)
            {
                return common;
            }
        }
        if (config.m_listenHostPools.m_enabled)
        {
            const int32_t listener = config.m_listenHostPools.m_pools.validate();
            if (listener != NI_OK)
            {
                return listener;
            }
        }
        if (config.m_dialHostPools.m_enabled)
        {
            const int32_t dial = config.m_dialHostPools.m_pools.validate();
            if (dial != NI_OK)
            {
                return dial;
            }
        }
        std::shared_ptr<NetServerResourceConfig> prepared(new NetServerResourceConfig(config));
        if (config.m_executor)
        {
            prepared->m_executor = std::make_shared<CTaskThreadConfig>(*config.m_executor);
        }
        if (config.m_filePools.m_thread)
        {
            prepared->m_filePools.m_thread = std::make_shared<CTaskThreadConfig>(*config.m_filePools.m_thread);
        }
        m_resources = prepared;
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetServerManager::listenHost(void* host, const char* address, uint32_t port, uint32_t maxPeers)
{
    const int32_t configured = NetGatewayHostOperation::configure(host, address);
    if (configured != NI_OK)
    {
        return configured;
    }
    return LibuvTcp::hostListen(host, address, port, maxPeers);
}

int32_t NetServerManager::connectHost(void* host, const char* address, uint32_t port, uint64_t* peer)
{
    const int32_t configured = NetGatewayHostOperation::configure(host, address);
    if (configured != NI_OK)
    {
        if (peer != nullptr)
        {
            *peer = 0;
        }
        return configured;
    }
    return LibuvTcp::hostConnect(host, address, port, peer);
}

int NetServerManager::init(const std::vector<std::string>& arguments)
{
    if (m_initialized || m_running || m_thread != 0 || m_task || !m_lease.isClosed() ||
        m_interruptInstalled || m_terminateInstalled || m_platformSignalInstalled)
    {
        return 1;
    }
    m_stop.store(false);
    m_completed = false;
    m_lifecycleFailed = false;
    g_gatewaySignal.store(false, std::memory_order_relaxed);
    int result = 1;
    try
    {
        result = prepare(arguments);
    }
    catch (...)
    {
        CSystem::writeTextOutput("NetServerManager startup failed\n", stderr);
    }
    if (result != 0)
    {
        return uninit() ? result : 1;
    }
    m_initialized = true;
    return 0;
}

/** 检查索引的键池和值池能否达到网关必须同时保留的项数
@param [in] index,entries 显式索引模板及本次启动所需条目数，entries 为正
@return 固定上限及增长条件允许达到所需条目数时返回 true，不执行调用方的增长策略
*/
static bool GatewayIndexCapacity(const LockFreeMapConfig& index, int32_t entries)
{
    for (const LockFreeMapPoolConfig* pool : { &index.nodes, &index.values })
    {
        if ((pool->maximumCapacity != -1 && pool->maximumCapacity < entries) || pool->blockRecordLimit == 0 ||
            (pool->initialCapacity < static_cast<size_t>(entries) &&
                (!pool->grow || (pool->initialCapacity != 0 && pool->blockRecordLimit == 1))))
        {
            return false;
        }
    }
    return true;
}

/** 按本次启动实际选用的来源检查线程；向共享管理器提交配置前先检查候选模板
@param [in] resources 本代显式提交的配置，空表示沿用进程已登记的资源
@param [in] directoryCache,localIpc 是否启动文件缓存和本机接收器
@return 线程可接纳首项任务、注册表可容纳额外线程时返回 true
*/
static bool GatewayThreadParameters(const NetServerResourceConfig* resources, bool directoryCache, bool localIpc)
{
    bool usesDefault = !resources || !resources->m_executor;
    if (!usesDefault && !resources->m_executor->acceptsStartupTask())
    {
        return false;
    }
    if (directoryCache)
    {
        const auto file = resources ? resources->m_filePools.m_thread : NetWork::nativeFileThreadConfig();
        if (file && !file->acceptsStartupTask())
        {
            return false;
        }
        usesDefault = usesDefault || !file;
    }
    const uint32_t additional = 1U + (localIpc ? 2U : 0U) + (directoryCache ? 1U : 0U);
    if (resources && localIpc)
    {
        const ProcessWorkConfig& ipc = resources->m_process;
        if (!ipc.m_readThread.acceptsStartupTask() || !ipc.m_receiveThread.acceptsStartupTask())
        {
            return false;
        }
        if (ipc.m_configureManager)
        {
            // configure 要求现有线程数为零，成功后使用该注册表及默认线程。
            return GatewayIndexCapacity(ipc.m_manager.m_threadMap, additional) &&
                (!usesDefault || ipc.m_manager.m_defaultThread.acceptsStartupTask());
        }
    }
    return CTaskThreadManager::instance().canStartThreads(additional, usesDefault);
}

int NetServerManager::prepare(const std::vector<std::string>& arguments)
{
    // 在取得进程租约和准备身份文件前拒绝旧入口，避免误用时产生副作用。
    for (const std::string& argument : arguments)
    {
        if (argument == "--legacy" || argument.compare(0, 9, "--legacy=") == 0)
        {
            CSystem::writeTextOutput("Legacy gateway mode has been removed; use --protocol=3\n", stderr);
            return 2;
        }
    }
    if (arguments.size() == 1 && arguments[0] == "--help")
    {
        const char* help =
            "NetServerManager [--identity-directory=<path>] [--listen=0.0.0.0] [--port=5203]\n"
            "An existing gateway is reused. Maintenance replacement requires --replace.\n"
            "The default identity directory is gateway beside the executable.\n"
            "Explicit TLS mode: --protocol=2 --certificate=<PEM file> --private-key=<PEM file> (paired options).\n"
            "NTW3: --protocol=3 [--advertise=<reachable numeric address>] [--seeds=<ip:port,...>], requires automatic node identity.\n"
            "Optional: --services=<credential file> --max-peers=256 --run-for-ms=0 --stop-file=<owned path>.\n";
        if (!CSystem::writeTextOutput(help, stdout))
        {
            CSystem::writeTextOutput("Cannot write gateway help\n", stderr);
            return 1;
        }
        return 0;
    }
    bool replace = false;
    std::map<std::string, std::string> options;
    for (const std::string& argument : arguments)
    {
        if (argument == "--replace" && !replace)
        {
            replace = true;
            continue;
        }
        if (CStringManager::Find(argument, '\0') != std::string::npos)
        {
            CSystem::writeTextOutput("Invalid gateway argument; use --help\n", stderr);
            return 2;
        }
        const size_t separator = CStringManager::Find(argument, '=');
        const std::string key = argument.substr(0, separator);
        if (separator == std::string::npos || separator + 1 == argument.size() ||
            (key != "--certificate" && key != "--private-key" && key != "--listen" && key != "--port" && key != "--max-peers" &&
             key != "--run-for-ms" && key != "--stop-file" && key != "--services" && key != "--identity-directory" &&
             key != "--protocol" && key != "--advertise" && key != "--seeds") ||
            options.count(key))
        {
            CSystem::writeTextOutput("Invalid gateway argument; use --help\n", stderr);
            return 2;
        }
        options[key] = argument.substr(separator + 1);
    }
    if (options.count("--certificate") != options.count("--private-key") ||
        (options.count("--certificate") && options.count("--identity-directory")))
    {
        CSystem::writeTextOutput("Invalid identity configuration; use --help\n", stderr);
        return 2;
    }
    NetGatewayConfiguration configuration(m_resources ? *m_resources : NetServerResourceConfig());
    const bool lowMemory = ProcessWorkMemory::needsLowMemory(ProcessWorkMemory::Role::Server);
    if (lowMemory)
    {
        auto& resources = configuration.m_resources;
        resources.m_process.useLowMemory();
        auto& receive = resources.m_receive;
        const int32_t blocks = ProcessWorkMemory::LowMemoryBlocks;
        const int32_t rounds = ProcessWorkMemory::LowMemoryGrowthRounds;
        receive.m_blocks = (std::min)(receive.m_blocks, blocks);
        receive.m_expandCount = (std::min)(receive.m_expandCount, blocks);
        receive.m_maxExpansions = receive.m_maxExpansions < 0 ? rounds : (std::min)(receive.m_maxExpansions, rounds);
        resources.m_node.m_localPeers = (std::min)(resources.m_node.m_localPeers, 8U);
        resources.m_legacy.m_localPeers = (std::min)(resources.m_legacy.m_localPeers, 8U);
    }
    uint32_t runForMs = 0;
    configuration.m_useHostPools = static_cast<bool>(m_resources);
    if (options.count("--listen"))
    {
        configuration.m_address = options["--listen"];
    }
    bool wildcard = false;
    if (!NetInterfaceDirectory::listenAddress(configuration.m_address, wildcard) ||
        (options.count("--port") && !GatewayNumber(options["--port"], 65535, configuration.m_port)) ||
        (options.count("--max-peers") && !GatewayNumber(options["--max-peers"], 256, configuration.m_peers)) ||
        configuration.m_peers == 0 ||
        (options.count("--run-for-ms") && !GatewayNumber(options["--run-for-ms"], 86400000, runForMs)))
    {
        CSystem::writeTextOutput("Invalid gateway configuration\n", stderr);
        return 2;
    }
    if ((options.count("--protocol") && (!GatewayNumber(options["--protocol"], 3, configuration.m_protocol) ||
        configuration.m_protocol < 2)) || (configuration.m_protocol == 3 && (options.count("--certificate") || options.count("--services"))))
    {
        CSystem::writeTextOutput("Invalid protocol configuration; NTW3 uses automatic identity and registration\n", stderr);
        return 2;
    }
    // 当前正式入口预置一台已知服务器；新增主机必须公布其实际可达地址。
    const auto advertise = options.find("--advertise");
    const bool deploymentDefault = configuration.m_address == "0.0.0.0";
    if ((advertise != options.end() && (configuration.m_protocol != 3 || !NetInterfaceDirectory::address(advertise->second))) ||
        (advertise == options.end() && configuration.m_protocol == 3 && wildcard && !deploymentDefault))
    {
        CSystem::writeTextOutput("Invalid advertised address or protocol\n", stderr);
        return 2;
    }
    configuration.m_advertise = advertise != options.end() ? advertise->second :
        (deploymentDefault ? "175.24.198.162" : configuration.m_address);
    if (options.count("--seeds"))
    {
        if (configuration.m_protocol != 3)
        {
            CSystem::writeTextOutput("Seeds require protocol 3\n", stderr); return 2;
        }
        const std::string& list = options["--seeds"];
        if (list.back() == ',')
        {
            CSystem::writeTextOutput("Invalid numeric seed list\n", stderr);
            return 2;
        }
        std::istringstream seeds(list);
        std::string seed;
        while (std::getline(seeds, seed, ','))
        {
            const size_t colon = CStringManager::ReserveFind(seed, ':');
            uint32_t port = 0;
            std::string address = colon == std::string::npos ? "" : seed.substr(0, colon);
            if (address.size() >= 2 && address.front() == '[' && address.back() == ']')
            {
                address = address.substr(1, address.size() - 2);
            }
            if (!GatewayNumber(seed.substr(colon + 1), 65535, port) || !configuration.m_seeds.insert(address, port))
            {
                CSystem::writeTextOutput("Invalid numeric seed list\n", stderr);
                return 2;
            }
        }
    }
    m_stopFile = options.count("--stop-file") ? options["--stop-file"] : "";
    if (!m_stopFile.empty())
    {
        m_stopFile = CSystem::resolveFilePathUtf8(m_stopFile, false);
        if (m_stopFile.empty() || GatewayStopFileState(m_stopFile) != 0)
        {
            CSystem::writeTextOutput("Invalid or existing stop file; use a fresh path in an owned directory\n", stderr);
            return 2;
        }
    }
    if (options.count("--services"))
    {
        if (!ReadGatewayServices(options["--services"], configuration.m_services))
        {
            CSystem::writeTextOutput("Invalid gateway service configuration\n", stderr);
            return 2;
        }
    }
    if (options.count("--certificate"))
    {
        if (!ReadGatewayFile(options["--certificate"], 131071, configuration.m_certificate) ||
            !ReadGatewayFile(options["--private-key"], 32767, configuration.m_privateKey))
        {
            CSystem::writeTextOutput("Invalid legacy TLS configuration\n", stderr);
            return 2;
        }
        const NetInterfaceTlsOptions tls = configuration.serverTls();
        NetInterfaceTlsHandle handle = nullptr;
        const int32_t status = NetInterface::tlsCreate(&tls, &handle, nullptr);
        NetInterface::tlsDestroy(handle);
        if (status < 0)
        {
            CSystem::writeTextOutput("Cannot prepare the explicit TLS credential pair\n", stderr);
            return status == NET_INTERFACE_TLS_MEMORY ? 1 : 2;
        }
    }
    if (!options.count("--certificate"))
    {
        const auto identityOption = options.find("--identity-directory");
        if (identityOption != options.end())
        {
            configuration.m_identityDirectory = identityOption->second;
        }
        else
        {
            const std::string directory = CSystem::parentDirectoryUtf8(CSystem::currentExecutablePathUtf8());
            if (directory.empty())
            {
                CSystem::writeTextOutput("Cannot locate the executable directory; specify --identity-directory\n", stderr);
                return 2;
            }
            configuration.m_identityDirectory = directory + "gateway";
        }
        const std::string boundDirectory = GatewayDataDirectory(configuration.m_identityDirectory);
#ifdef _WIN32
        if (boundDirectory.empty() && configuration.m_identityDirectory.compare(0, 4, "\\\\?\\") == 0)
        {
            CSystem::writeTextOutput("Cannot bind the extended identity directory to the same Win32 path\n", stderr);
            return 2;
        }
#endif
        configuration.m_identityDirectory = boundDirectory;
        if (configuration.m_protocol == 3 && NetGatewayIdentity::dataPath(boundDirectory, "nodes.cache").size() >
            kNetGatewayCacheWritablePathBytes)
        {
            CSystem::writeTextOutput("Gateway cache path is too long for an atomic write\n", stderr);
            return 2;
        }
        const int conflict = configuration.m_identityDirectory.empty() ? 1 :
            GatewayStopPathConflicts(m_stopFile, configuration.m_identityDirectory);
        if (conflict < 0)
        {
            CSystem::writeTextOutput("Cannot verify gateway stop file and data directory names\n", stderr);
            return 1;
        }
        if (conflict != 0)
        {
            CSystem::writeTextOutput("Invalid gateway data directory or conflicting stop file\n", stderr);
            return 2;
        }
    }
    // 首次观察固定本对象目标代次；显式替换完成资源预检后仍只能请求该旧代退出。
    bool existing = false;
    const int32_t acquired = m_lease.acquire(false, configuration.m_resources.m_leaseWaitMs, existing);
    if (acquired < 0)
    {
        CSystem::writeTextOutput("Cannot acquire gateway process lease\n", stderr);
        return 1;
    }
    if (acquired == 0 && !existing)
    {
        CSystem::writeTextOutput("Gateway process lease was not acquired\n", stderr);
        return 1;
    }
    if (acquired == 0 && !replace)
    {
        return CSystem::writeTextOutput("NetServerManager_REUSED: existing instance retained; arguments not applied\n", stderr) ? 0 : 1;
    }
    // 普通复用不接管资源；新一代只预检所选协议的池，先于身份签发和对旧实例的停止请求。
    const bool node = configuration.m_protocol == 3;
    const bool localIpc = node || !configuration.m_services.empty();
    if (localIpc && !NetSenderDesktopBackend::processWork().canStartExclusiveReceive())
    {
        CSystem::writeTextOutput("Gateway IPC receiver or callback is already in use\n", stderr);
        return 1;
    }
    if (!(node ? configuration.m_resources.m_node.validPools(configuration.m_seeds.endpoints().size()) :
        configuration.m_resources.m_legacy.m_direct.validPools()))
    {
        CSystem::writeTextOutput("Invalid gateway transport or node pool configuration\n", stderr);
        return 1;
    }
    if (!options.count("--certificate"))
    {
#ifdef _WIN32
        const size_t leaf = m_stopFile.find_last_of("/\\") + 1;
        if (!m_stopFile.empty() && GatewayDosAliasLeaf(m_stopFile.substr(leaf)))
        {
            const int conflict = GatewayStopPathConflicts(m_stopFile, configuration.m_identityDirectory, true);
            if (conflict != 0 || GatewayStopFileState(m_stopFile) < 0)
            {
                CSystem::writeTextOutput("Invalid or unresolved stop-file alias\n", stderr);
                return conflict < 0 ? 1 : 2;
            }
        }
#endif
        const int identityStatus = LoadGatewayIdentity(configuration);
        if (identityStatus != 0)
        {
            return identityStatus;
        }
    }
    // 只有即将启动网关的命令才登记进程宿主；替换失败应发生在请求旧进程退出之前。
    if (configureHost() != NI_OK)
    {
        CSystem::writeTextOutput("Cannot register gateway network host\n", stderr);
        return 1;
    }
    // 文件池和 ProcessWork 均由进程持有。仅在本代会使用时配置，旧租约的停止请求须在预检之后。
    const bool directoryCache = node && NetWork::nativeFileIoConfigured();
    if (!GatewayThreadParameters(m_resources.get(), directoryCache, localIpc))
    {
        CSystem::writeTextOutput("Cannot configure gateway threads\n", stderr);
        return 1;
    }
    if (m_resources || lowMemory || (localIpc && NetSenderDesktopBackend::processWork().lowMemoryMode()))
    {
        if ((m_resources && directoryCache && NetWork::configureFilePools(m_resources->m_filePools) != NI_OK) ||
            (localIpc && !NetSenderDesktopBackend::processWork().configure(configuration.m_resources.m_process)))
        {
            CSystem::writeTextOutput("Cannot configure gateway resources\n", stderr);
            return 1;
        }
        // 重配注册表不会重置进程的单调线程编号；核实刚生效的双池和剩余编号。
        if (localIpc && configuration.m_resources.m_process.m_configureManager &&
            !CTaskThreadManager::instance().canStartThreads(directoryCache ? 4U : 3U, false))
        {
            CSystem::writeTextOutput("Cannot register gateway threads\n", stderr);
            return 1;
        }
    }
    // 网关使用实际登记的进程模板；启动本机运输前须能接纳一整条 NIP2 报文。
    if (localIpc)
    {
        ProcessWork& work = NetSenderDesktopBackend::processWork();
        const NetGatewayReceiveConfig& receive = configuration.m_resources.m_receive;
        if (work.configuredReceivePayloadLimit(receive.m_blockBytes, receive.m_blocks) < 16440)
        {
            CSystem::writeTextOutput("Gateway IPC receiver is occupied or its configuration cannot accept a full packet\n", stderr);
            return 1;
        }
    }
    if (acquired == 0 && m_lease.acquire(true, configuration.m_resources.m_leaseWaitMs) != 1)
    {
        CSystem::writeTextOutput("Previous gateway did not release its lease\n", stderr);
        return 1;
    }
    if (!installSignals())
    {
        CSystem::writeTextOutput("Cannot install gateway stop handlers\n", stderr);
        return 1;
    }
    // 主线程实际发布 READY 后才开始计时，允许嵌入方在 init 与 run 之间做准备。
    m_lifecyclePollMs = configuration.m_resources.m_lifecyclePollMs;
    m_runForMs = runForMs;
    m_task.reset(new NetGatewayTask(configuration));
    m_thread = m_resources && m_resources->m_executor ? CTaskThreadManager::instance().init(*m_resources->m_executor) :
        CTaskThreadManager::instance().init();
    if (m_thread == 0)
    {
        CSystem::writeTextOutput("Cannot start gateway executor thread\n", stderr);
        return 1;
    }
    std::shared_ptr<CTaskThread> executor = CTaskThreadManager::instance().getThreadInterface(m_thread);
    if (!executor)
    {
        CSystem::writeTextOutput("Cannot create gateway executor\n", stderr);
        return 1;
    }
    if (!executor->tryPostTaskResult(m_task, 1, true, false).m_committed)
    {
        CSystem::writeTextOutput("Cannot submit gateway startup task\n", stderr);
        return 1;
    }
    executor.reset();
    return 0;
}

bool NetServerManager::installSignals()
{
#ifdef _WIN32
    m_previousInterrupt = std::signal(SIGINT, GatewaySignal);
    if (m_previousInterrupt == SIG_ERR)
#else
    struct sigaction stopAction = {};
    stopAction.sa_handler = GatewaySignal;
    stopAction.sa_flags = SA_RESTART;
    if (sigemptyset(&stopAction.sa_mask) != 0 || sigaction(SIGINT, &stopAction, &m_previousInterrupt) != 0)
#endif
    {
        return false;
    }
    m_interruptInstalled = true;
#ifdef _WIN32
    m_previousTerminate = std::signal(SIGTERM, GatewaySignal);
    if (m_previousTerminate == SIG_ERR)
#else
    if (sigaction(SIGTERM, &stopAction, &m_previousTerminate) != 0)
#endif
    {
        return false;
    }
    m_terminateInstalled = true;
#ifdef _WIN32
    if (!SetConsoleCtrlHandler(GatewayConsoleSignal, TRUE))
    {
        return false;
    }
    m_platformSignalInstalled = true;
#else
    if (sigaction(SIGPIPE, nullptr, &m_previousPipe) != 0)
    {
        return false;
    }
    if (m_previousPipe.sa_handler == SIG_DFL)
    {
        struct sigaction handled = {};
        // 默认动作可能已有被宿主屏蔽的挂起信号；安装非终止处理器时保留该信号。
        handled.sa_handler = [](int) {};
        handled.sa_flags = SA_RESTART;
        if (sigemptyset(&handled.sa_mask) != 0 || sigaction(SIGPIPE, &handled, nullptr) != 0)
        {
            return false;
        }
        m_platformSignalInstalled = true;
    }
#endif
    return true;
}

void NetServerManager::stop()
{
    m_stop.store(true);
}

bool NetServerManager::stopTask()
{
    stop();
    try
    {
        if (m_leaseReady)
        {
            if (m_lease.setReady(false))
            {
                m_leaseReady = false;
            }
            else
            {
                m_lifecycleFailed = true;
                CSystem::writeTextOutput("Cannot revoke gateway readiness\n", stderr);
            }
        }
        if (m_task)
        {
            m_task->stopTask();
        }
        if (m_thread != 0)
        {
            const CTaskThreadResult joined = CTaskThreadManager::instance().waitForEnd(m_thread);
            if (joined.m_status != CTaskThreadOk && joined.m_status != CTaskThreadNotFound)
            {
                m_lifecycleFailed = true;
                return false;
            }
            m_thread = 0;
        }
        return true;
    }
    catch (...)
    {
        m_lifecycleFailed = true;
        CSystem::writeTextOutput("NetServerManager cannot finish task cleanup\n", stderr);
        return false;
    }
}

int NetServerManager::run()
{
    if (!m_initialized || m_running || m_completed)
    {
        return 1;
    }
    if (!m_task)
    {
        m_completed = true;
        return 0;
    }
    m_running = true;
    int result = 1;
    try
    {
        bool announced = false;
        uint64_t deadline = 0;
        while (!m_task->done())
        {
            bool leaseStop = false;
            if (!m_lease.stopRequested(leaseStop))
            {
                CSystem::writeTextOutput("Cannot inspect gateway stop request\n", stderr);
                m_lifecycleFailed = true;
                break;
            }
            bool stopRequested = m_stop.load() || g_gatewaySignal.load(std::memory_order_relaxed) || leaseStop;
            if (announced && m_runForMs != 0 && NetInterface::monotonicMilliseconds() >= deadline)
            {
                stopRequested = true;
            }
            if (!stopRequested && !m_stopFile.empty())
            {
                const int state = GatewayStopFileState(m_stopFile);
                if (state < 0)
                {
                    CSystem::writeTextOutput("Cannot inspect gateway stop file\n", stderr);
                    m_lifecycleFailed = true;
                }
                stopRequested = state != 0;
            }
            if (stopRequested)
            {
                break;
            }
            const uint32_t readyPort = m_task->port();
            if (announced && readyPort == 0)
            {
                // 工作线程已经撤回监听，可以先撤销租约，再等待缓存或运输清理完毕。
                break;
            }
            if (!announced && readyPort != 0)
            {
                if (!m_lease.setReady(true))
                {
                    bool stopping = false;
                    if (!m_lease.stopRequested(stopping) || !stopping)
                    {
                        CSystem::writeTextOutput("Cannot publish gateway readiness\n", stderr);
                        m_lifecycleFailed = true;
                    }
                    break;
                }
                m_leaseReady = true;
                const std::string announcement = CStringManager::Format("GATEWAY_READY port=%u pid=%u\n", readyPort,
                    static_cast<uint32_t>(CSystem::currentProcessPid()));
                if (announcement.empty() || !CSystem::writeTextOutput(announcement.c_str(), stdout))
                {
                    CSystem::writeTextOutput("Cannot write gateway readiness\n", stderr);
                    m_lifecycleFailed = true;
                    break;
                }
                announced = true;
                if (m_runForMs != 0)
                {
                    deadline = NetInterface::monotonicMilliseconds() + m_runForMs;
                }
            }
            uint32_t sleepMs = m_lifecyclePollMs;
            if (announced && m_runForMs != 0)
            {
                const uint64_t now = NetInterface::monotonicMilliseconds();
                const uint64_t remaining = deadline > now ? deadline - now : 0;
                if (remaining < sleepMs)
                {
                    sleepMs = remaining > 0 ? static_cast<uint32_t>(remaining) : 1;
                }
            }
            CSystem::Sleep(sleepMs);
        }
        if (stopTask() && !m_lifecycleFailed && m_task->error() == 0)
        {
            if (CSystem::writeTextOutput("GATEWAY_STOPPED\n", stdout))
            {
                result = 0;
            }
            else
            {
                CSystem::writeTextOutput("Cannot write gateway stop notification\n", stderr);
            }
        }
        else
        {
            const std::string error = CStringManager::Format("NetServerManager shutdown failed: lifecycle=%s task=%d\n",
                m_lifecycleFailed ? "failed" : "ok", m_task->error());
            CSystem::writeTextOutput(error.empty() ? "NetServerManager shutdown failed\n" : error.c_str(), stderr);
        }
    }
    catch (...)
    {
        CSystem::writeTextOutput("NetServerManager run failed\n", stderr);
        stopTask();
    }
    m_running = false;
    m_completed = true;
    return result;
}

bool NetServerManager::uninit()
{
    if (m_running)
    {
        stop();
        return false;
    }
    if (!stopTask())
    {
        return false;
    }
    m_task.reset();
    m_stopFile.clear();
    bool restored = true;
    if (m_platformSignalInstalled)
    {
#ifdef _WIN32
        const bool removed = SetConsoleCtrlHandler(GatewayConsoleSignal, FALSE) != FALSE;
#else
        const bool removed = sigaction(SIGPIPE, &m_previousPipe, nullptr) == 0;
#endif
        if (removed)
        {
            m_platformSignalInstalled = false;
        }
        else
        {
            restored = false;
        }
    }
    if (m_interruptInstalled)
    {
#ifdef _WIN32
        if (std::signal(SIGINT, m_previousInterrupt) != SIG_ERR)
#else
        if (sigaction(SIGINT, &m_previousInterrupt, nullptr) == 0)
#endif
        {
            m_interruptInstalled = false;
        }
        else
        {
            restored = false;
        }
    }
    if (m_terminateInstalled)
    {
#ifdef _WIN32
        if (std::signal(SIGTERM, m_previousTerminate) != SIG_ERR)
#else
        if (sigaction(SIGTERM, &m_previousTerminate, nullptr) == 0)
#endif
        {
            m_terminateInstalled = false;
        }
        else
        {
            restored = false;
        }
    }
    const bool revoked = !m_leaseReady;
    if (!m_lease.release())
    {
        CSystem::writeTextOutput("Cannot release gateway process lease\n", stderr);
        return false;
    }
    m_leaseReady = false;
    m_initialized = false;
    m_completed = false;
    return restored && revoked;
}

/** 进程入口，只读取平台参数并顺序调用管理器的生命周期
@param [in] argc 原平台参数数量
@param [in] argv 原平台参数，Windows经CSystem读取Unicode命令行
@return 正常退出或复用0，启动运行失败1，参数错误2
*/
int main(int argc, char** argv)
{
    try
    {
#ifdef _WIN32
        if (!CDump::declareDumpFile())
        {
            std::fputs("Cannot install gateway crash diagnostics\n", stderr);
        }
#endif
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments))
        {
            return 2;
        }
        NetServerManager& manager = NetServerManager::instance();
        int result = manager.init(arguments);
        if (result == 0)
        {
            result = manager.run();
        }
        return manager.uninit() ? result : 1;
    }
    catch (...)
    {
        CSystem::writeTextOutput("NetServerManager entry failed\n", stderr);
        return 1;
    }
}

// 嵌入式宿主 main 使用示例。使用此入口时替换上面的命令行 main。
// 不带参数展示帮助；例如传 --listen=127.0.0.1 --port=0 --run-for-ms=700 可做短时回环运行。
// int main(int argc, char** argv)
// {
// #ifdef _WIN32
//     if (!CDump::declareDumpFile())
//     {
//         std::fputs("Cannot install gateway crash diagnostics\n", stderr);
//     }
// #endif
//     std::vector<std::string> options;
//     if (!CSystem::commandArguments(argc, argv, options))
//     {
//         return 2;
//     }
//     if (options.empty())
//     {
//         options.push_back("--help");
//     }
//     NetServerResourceConfig resources;
//     resources.m_receive.m_blocks = 128;
//     resources.m_node.m_listenHandshakeMs = 8000;
//     NetServerManager& manager = NetServerManager::instance();
//     if (manager.configure(resources) != NI_OK)
//     {
//         return 1;
//     }
//     int status = manager.init(options);
//     if (status == 0)
//     {
//         // 需要提前退出时，普通线程可以调用 manager.stop()，由 run 所在线程回收。
//         status = manager.run();
//     }
//     return manager.uninit() ? status : 1;
// }