#include "NetServerTestOutput.h"
// 白盒用例借用正式生命周期实现，进程命令行入口单独保留在 NetServerManagerTest.cpp。
#include "NetServerConfigurationTest.h"
#define CSystem NetServerConfigurationSystem
#include "../../NetSender/NetSender/src/NetSenderServerLease.cpp"
#define main NetServerManagerApplicationMain
#include "../../NetServerManager/NetServerManager/NetServerManager.cpp"
#undef main
#undef CSystem
#ifndef _WIN32
#include <unistd.h>
#endif
#include "../../NetServerManager/NetServerManager/NetGatewayAuthority.h"
#include "../../NetServerManager/NetServerManager/NetServerEnrollment.h"

// 用例 42 先向系统申请本轮独有的测试租约，再模拟普通命令复用已有实例。
static bool g_testExistingGateway = false;
static std::string g_testLeaseRole;
// 记录进入测试租约入口的次数，供路径边界用例区分参数拒绝与系统拒绝。
static uint32_t g_testLeaseCalls = 0;

std::string NetServerConfigurationSystem::sharedApplicationDataDirectory()
{
    return g_testLeaseRole;
}

int32_t NetServerConfigurationLease::acquire(bool replace, uint32_t timeoutMs)
{
    bool existing = false;
    return acquire(replace, timeoutMs, existing);
}

int32_t NetServerConfigurationLease::acquire(bool replace, uint32_t timeoutMs, bool& existing)
{
    ++g_testLeaseCalls;
    if (!g_testLeaseRole.empty())
    {
        return NetSenderServerLease::acquire(replace, timeoutMs, existing);
    }
    existing = g_testExistingGateway && !replace;
    return existing ? 0 : -1;
}

bool NetServerConfigurationTest::registerTestHost()
{
    return RegisterGatewayHost(LibuvTcp::hostListen, LibuvTcp::hostConnect) == NI_OK;
}

int NetServerConfigurationTest::commandHostChild()
{
    NetServerManager& manager = NetServerManager::instance();
    // 在唯一测试名称处建立不兼容的对象，由系统拒绝管理器的真实租约申请。
    const std::string token = CSystem::uuid(0);
    if (token.empty())
    {
        return 1;
    }
    const std::string role = "NetServerLeaseTest." + token;
    const std::string control = CSystem::joinPath(CSystem::canonicalPathUtf8(".", false, true), role + "-control");
    std::string boot;
    if (!CSystem::systemBootIdentity(boot))
    {
        return 1;
    }
    const std::string parent = CSystem::joinPath(control, "xueyelingshuang");
    const std::string rolePath = CSystem::joinPath(parent, "NetServerManager");
    const std::string bootPath = CSystem::joinPath(rolePath, boot);
    const std::string owner = CSystem::joinPath(bootPath, "coordinator.bin");
    if (!CSystem::createDirectoriesUtf8(owner))
    {
        return 1;
    }
    g_testLeaseRole = control;
    const int denied = manager.init({"--listen=127.0.0.1", "--identity-directory=" + role});
    g_testLeaseRole.clear();
    const bool released = manager.uninit();
    bool cleaned = true;
    for (const std::string& directory : {owner, bootPath, rolePath, parent, control})
    {
#ifdef _WIN32
        cleaned = RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) != FALSE && cleaned;
#else
        cleaned = rmdir(directory.c_str()) == 0 && cleaned;
#endif
    }
    if (denied != 1 || !released || !cleaned || !CSystem::canonicalPathUtf8(role, true, true).empty())
    {
        return 1;
    }
    g_testExistingGateway = true;
    for (int pass = 0; pass < 2; ++pass)
    {
        if (manager.init({"--help"}) != 0 || manager.run() != 0 || !manager.uninit() ||
            manager.init({"--port=-1"}) != 2 || !manager.uninit() ||
            manager.init({"--listen=127.0.0.1", "--identity-directory=."}) != 0 ||
            manager.run() != 0 || !manager.uninit())
        {
            return 1;
        }
        if (pass == 0 && !registerTestHost())
        {
            return 1;
        }
    }
    // 当前是独立子进程，令 stderr 只读，验证复用通知无法交付时的退出码。
    if (!RedirectServerTestOutput(stderr, false))
    {
        return 1;
    }
    const int status = manager.init({"--listen=127.0.0.1", "--identity-directory=."});
    return manager.uninit() && status == 1 ? 0 : 1;
}

/** 白盒资源和路由测试不具备身份签发能力；真实身份流程由单独的管理器子进程测试
@param [in] name,request 身份名和 CSR，均不读取
@param [in] entropy,context 随机回调和上下文，均不调用
@param [out] certificate 清空
@return NI_NOT_SUPPORTED
*/
int32_t NetGatewayAuthority::issueLocalIdentity(const std::string& name, const std::string& request,
    NetInterfaceEntropyFunction entropy, void* context, std::string& certificate)
{
    (void)name;
    (void)request;
    (void)entropy;
    (void)context;
    certificate.clear();
    return NI_NOT_SUPPORTED;
}

/** 资源和路由白盒用例拒绝服务注册，不链接正式注册凭证
@param [in] statement,size 待验证字节及长度
@param [in] proof,proofSize 注册证明及长度
@return NI_NOT_SUPPORTED
*/
int32_t NetServerEnrollment::verify(const uint8_t* statement, uint32_t size, const uint8_t* proof, uint32_t proofSize)
{
    (void)statement;
    (void)size;
    (void)proof;
    (void)proofSize;
    return NI_NOT_SUPPORTED;
}

bool NetServerConfigurationTest::serviceInput()
{
    // 独立生成的测试文本仅用于解析，不发起注册或建立认证连接。
    const std::string value(64, 'a');
    std::vector<NetGatewayServiceCredential> records;
    const std::string first = "# local\r\n\r\n0=" + value + "\r\n4294967295=" + value;
    if (!ParseGatewayServices(first, records) || records.size() != 2 ||
        records[0].m_product != 0 || records[1].m_product != UINT32_MAX ||
        records[0].m_secret[0] != 0xaa || records[1].m_secret[31] != 0xaa)
    {
        return false;
    }
    const std::string invalid[] = { "", "1=", "1=" + value + "a", "4294967296=" + value,
        "1=" + value + "\n1=" + value, "2=" + std::string(63, 'a') + "x", "1=" + std::string(64, '0') };
    for (const auto& text : invalid)
    {
        if (ParseGatewayServices(text, records) || records.size() != 2 || records[1].m_product != UINT32_MAX)
        {
            return false;
        }
    }
    std::string limit;
    for (unsigned product = 1; product <= 32; ++product)
    {
        limit += std::to_string(product) + "=" + value + "\n";
    }
    if (!ParseGatewayServices(limit, records) || records.size() != 32)
    {
        return false;
    }
    if (ParseGatewayServices(limit + "33=" + value, records) || records.size() != 32 || records.back().m_product != 32)
    {
        return false;
    }
    // 文件边界包含注释字节；超过上限时保留前一次成功加载的记录。
    const std::string token = CSystem::uuid(0);
    if (token.empty())
    {
        return false;
    }
    const std::string path = CSystem::joinPath(CSystem::canonicalPathUtf8(".", true, true), "ServerServices-" + token);
    const std::wstring wide = CStringManager::Utf8ToUnicode(path);
    FILE* file = CSystem::openPrivateBinaryOutputFile(wide);
    if (!file)
    {
        return false;
    }
    const std::string exact = "5=" + value + "\n#" + std::string(8192 - 68, 'a');
    const bool written = CSystem::writeBinaryOutputFile(file, exact.data(), exact.size());
    const bool closed = CSystem::closeBinaryOutputFile(file);
    const bool accepted = written && closed && ReadGatewayServices(path, records) && records.size() == 1 && records[0].m_product == 5;
    intptr_t handle = CSystem::openFileHandle(path.c_str(), 3);
    const uint8_t extra = 'x';
    const bool extended = handle != -1 && CSystem::writeFileHandle(handle, exact.size(), &extra, 1);
    const bool finished = CSystem::closeFileHandle(&handle);
    const bool rejected = extended && finished && !ReadGatewayServices(path, records) &&
        records.size() == 1 && records[0].m_product == 5;
    return CSystem::deleteFile(wide) && accepted && rejected;
}

/** 在用例独有的父目录内获得真实文件系统对两个名字的判断，再核对启动参数校验
@param [in] parent 已排他创建的空目录
@param [in] name,alternate 将要创建的名称及停止标记拼写
@param [in] reserved 为 true 时比较数据目录内的固定文件名，否则比较待创建的祖先
@return 预期与实测一致且临时项已清理时为 true
*/
static bool GatewayTestPathAlias(const std::string& parent, const std::string& name, const std::string& alternate, bool reserved)
{
    const std::string target = NetGatewayIdentity::dataPath(parent, name);
    const std::string stop = NetGatewayIdentity::dataPath(parent, alternate);
    const std::wstring path = CStringManager::Utf8ToUnicode(target);
    FILE* file = CSystem::openPrivateBinaryOutputFile(path);
    if (file == nullptr)
    {
        return false;
    }
    const bool closed = CSystem::closeBinaryOutputFile(file);
    const int actual = GatewayStopFileState(stop);
    const bool cleaned = CSystem::deleteFile(path);
    if (!closed || !cleaned || actual < 0)
    {
        return false;
    }
    const std::string identity = reserved ? parent : NetGatewayIdentity::dataPath(target, "gateway");
    if (GatewayStopPathConflicts(stop, identity) != actual)
    {
        return false;
    }
    if (actual == 1)
    {
        NetServerManager& manager = NetServerManager::instance();
        const int status = manager.init({ "--listen=127.0.0.1", "--port=0", "--identity-directory=" + identity, "--stop-file=" + stop });
        return manager.uninit() && status == 2 && GatewayStopFileState(stop) == 0;
    }
    return GatewayStopFileState(stop) == 0;
}

#ifdef _WIN32
/** 创建并移除长目录，按当前卷实际分配的短名核对待建身份目录的绑定
@param [in] parent 本次用例独占的现存空目录，须允许创建和删除子目录
@param [in] name 长目录名，覆盖普通前缀及前缀本身含波浪号的情形
@param [in] fallback 当前卷不分配短名时用于检查独立拼写的合法短名
@return 绑定符合该卷的实际行为，且临时目录清理成功时为 true
*/
static bool GatewayTestDosDirectory(const std::string& parent, const std::string& name, const std::string& fallback)
{
    const std::string target = NetGatewayIdentity::dataPath(parent, name);
    const std::wstring wide = CStringManager::Utf8ToUnicode(target);
    if (!CreateDirectoryW(wide.c_str(), nullptr))
    {
        return false;
    }
    WIN32_FIND_DATAW entry = {};
    HANDLE search = FindFirstFileW(wide.c_str(), &entry);
    const bool queried = search != INVALID_HANDLE_VALUE && FindClose(search) != FALSE;
    if (!RemoveDirectoryW(wide.c_str()) || !queried)
    {
        return false;
    }

    const bool enabled = entry.cAlternateFileName[0] != 0;
    const std::string alternate = enabled ? CStringManager::UnicodeToUtf8(entry.cAlternateFileName) : fallback;
    if (!enabled)
    {
        std::printf("SKIP actual DOS directory alias for %s: volume assigned none; checking independent spelling\n", name.c_str());
    }
    const std::string marker = NetGatewayIdentity::dataPath(parent, alternate);
    const std::string identity = NetGatewayIdentity::dataPath(target, "gateway");
    const int checked = GatewayStopPathConflicts(marker, identity, true);
    const bool present = GetFileAttributesW(wide.c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool cleaned = !present || RemoveDirectoryW(wide.c_str()) != FALSE;
    return cleaned && checked == (enabled ? 1 : 0) && present == !enabled;
}

/** 同时核对冲突判断与真实参数入口，拒绝型租约替身保证不启动业务网关
@param [in] parent,leaf 停止标记的现存父目录及尚不存在的叶名
@param [in] identity 现存身份目录
@param [in] rejected 是否应在租约之前拒绝停止标记
@return 判定、返回码、租约调用次数及文件状态均符合预期时为 true
*/
static bool GatewayTestDosStopRule(const std::string& parent, const std::string& leaf,
    const std::string& identity, bool rejected)
{
    const std::string marker = NetGatewayIdentity::dataPath(parent, leaf);
    const int expected = rejected ? 1 : 0;
    const bool conflict = GatewayStopPathConflicts(marker, identity) == expected &&
        GatewayStopPathConflicts(marker, identity, true) == expected;
    const uint32_t before = g_testLeaseCalls;
    NetServerManager& manager = NetServerManager::instance();
    const int status = manager.init({"--replace", "--listen=127.0.0.1", "--port=0",
        "--identity-directory=" + identity, "--stop-file=" + marker});
    const bool released = manager.uninit();
    const bool correct = conflict && released && status == (rejected ? 2 : 1) &&
        g_testLeaseCalls - before == (rejected ? 0U : 1U) && GatewayStopFileState(marker) == 0;
    if (!correct)
    {
        std::printf("DOS stop rule failed: %s rejected=%d status=%d lease-calls=%u\n",
            leaf.c_str(), rejected ? 1 : 0, status, g_testLeaseCalls - before);
    }
    return correct;
}

/** 探测身份及缓存临时文件实际分配的短名，删除探测文件后核对启动前的保留规则
@param [in] parent 本次用例独占的现存目录
@param [in] name 与生产临时叶名格式相同的测试文件名
@return 短名已保护且测试文件已清理，或该卷明确未分配短名时为 true
*/
static bool GatewayTestDosTemporary(const std::string& parent, const std::string& name)
{
    const std::wstring wide = CStringManager::Utf8ToUnicode(NetGatewayIdentity::dataPath(parent, name));
    FILE* file = CSystem::openPrivateBinaryOutputFile(wide);
    if (!file)
    {
        return false;
    }
    const bool closed = CSystem::closeBinaryOutputFile(file);
    WIN32_FIND_DATAW entry = {};
    HANDLE search = FindFirstFileW(wide.c_str(), &entry);
    const bool queried = search != INVALID_HANDLE_VALUE && FindClose(search) != FALSE;
    const std::string alternate = CStringManager::UnicodeToUtf8(entry.cAlternateFileName);
    const bool observed = alternate.empty() || GatewayStopFileState(NetGatewayIdentity::dataPath(parent, alternate)) == 1;
    const bool removed = CSystem::deleteFile(wide);
    if (!closed || !queried || !observed || !removed)
    {
        return false;
    }
    if (alternate.empty())
    {
        std::printf("SKIP actual DOS temporary alias for %s: volume assigned none; rule cases still run\n", name.c_str());
        return true;
    }
    return GatewayTestDosStopRule(parent, alternate, parent, true);
}

/** 保留同身份目录的所有可能短名，并核对主名边界和不同父目录不受影响
@param [in] parent 本次用例独占的现存空目录
@return 所有规则、真实绑定及文件清理符合预期时为 true
*/
static bool GatewayTestDosAliases(const std::string& parent)
{
    const std::string other = NetGatewayIdentity::dataPath(parent, "other-identity");
    const std::wstring wide = CStringManager::Utf8ToUnicode(other);
    if (!CreateDirectoryW(wide.c_str(), nullptr))
    {
        return false;
    }
    bool correct = true;
    for (const char* leaf : {"NODES~1.CAC", "stop~1.cac", "NODESC~1.ABC", "NOABCD~1.ABC",
        "IDENTI~1.ABC", "LO~ABC~1", "A~1.A~1", "A~1", "A~123456"})
    {
        const bool recognized = GatewayDosAliasLeaf(leaf);
        if (!recognized)
        {
            std::printf("DOS alias recognition failed: %s\n", leaf);
        }
        correct = recognized && correct;
        correct = GatewayTestDosStopRule(parent, leaf, parent, true) && correct;
        correct = GatewayTestDosStopRule(parent, leaf, other, false) && correct;
    }
    for (const char* leaf : {"nodes~backup.cac", "stop~x", "~1", "A~", "A~1.ABCD",
        "ABCDEFG~1", "A~1234567", "A~1.A.B", "A ~1", "A.1~2"})
    {
        correct = !GatewayDosAliasLeaf(leaf) && correct;
    }
    for (const char* leaf : {"nodes~backup.cac", "stop~x", "A.1~2"})
    {
        correct = GatewayTestDosStopRule(parent, leaf, parent, false) && correct;
    }
    const bool removed = RemoveDirectoryW(wide.c_str()) != FALSE;
    correct = GatewayTestDosDirectory(parent, "gateway-long-directory", "GATEWA~1") && correct;
    correct = GatewayTestDosDirectory(parent, "LO~ABCDirectory", "LO~ABC~1") && correct;
    correct = GatewayTestDosTemporary(parent, "nodes.cache.tmp.abcdef0123456789abcdef0123456789ab") && correct;
    correct = GatewayTestDosTemporary(parent, "identity.tmp.abcdef0123456789abcdef0123456789ab") && correct;
    return correct && removed;
}

/** 在独有父目录中同时创建普通目录及尾点目录，校验扩展拼写不会启动另一个节点
@param [in] parent 本用例拥有的现存目录
@return 现存及待创建的普通目录可绑定，尾点目录在申请租约前被拒绝，测试目录全部移除时返回 true
*/
static bool GatewayTestExtendedDirectory(const std::string& parent)
{
    const std::string canonical = CSystem::canonicalPathUtf8(parent, true, true);
    if (canonical.empty())
    {
        return false;
    }
    std::string extended = canonical.compare(0, 2, "//") == 0 ? "\\\\?\\UNC\\" + canonical.substr(2) : "\\\\?\\" + canonical;
    for (char& byte : extended)
    {
        if (byte == '/')
        {
            byte = '\\';
        }
    }
    const std::string ordinary = extended + "\\node";
    const std::string dotted = ordinary + ".";
    const std::wstring ordinaryWide = CStringManager::Utf8ToUnicode(ordinary);
    const std::wstring dottedWide = CStringManager::Utf8ToUnicode(dotted);
    if (!CreateDirectoryW(ordinaryWide.c_str(), nullptr))
    {
        return false;
    }
    const bool created = CreateDirectoryW(dottedWide.c_str(), nullptr) != FALSE;
    const DWORD createError = created ? ERROR_SUCCESS : GetLastError();
    const std::string expected = NetGatewayIdentity::dataPath(canonical, "node");
    bool correct = GatewayDataDirectory(ordinary) == expected && GatewayDataDirectory(ordinary + "\\new") == expected + "/new" &&
        GatewayDataDirectory(ordinary + "\\new.").empty();
    if (correct && created)
    {
        correct = GatewayDataDirectory(dotted).empty() && GatewayDataDirectory(dotted + "\\new").empty();
        if (correct)
        {
            NetServerManager& manager = NetServerManager::instance();
            const int result = manager.init({"--replace", "--port=0", "--identity-directory=" + dotted});
            correct = manager.uninit() && result == 2;
        }
    }
    else if (!created)
    {
        const bool unsupported = createError == ERROR_ALREADY_EXISTS || createError == ERROR_INVALID_NAME ||
            createError == ERROR_NOT_SUPPORTED || createError == ERROR_INVALID_PARAMETER;
        if (unsupported) { std::printf("SKIP distinct trailing-dot directory on this volume (Win32 %lu)\\n", createError); }
        correct = correct && unsupported;
    }
    const bool removedDotted = !created || RemoveDirectoryW(dottedWide.c_str()) != FALSE;
    const bool removedOrdinary = RemoveDirectoryW(ordinaryWide.c_str()) != FALSE;
    return correct && removedDotted && removedOrdinary;
}
#else
/** 在独有目录里验证符号链接后的 .. 指向链接目标的父目录，首次创建的身份及缓存使用该位置
@param [in] parent 本用例排他创建的空目录
@return 路径、停止标记和清理都符合预期时返回 true
*/
static bool GatewayTestSymlinkParent(const std::string& parent)
{
    const std::string real = NetGatewayIdentity::dataPath(parent, "real");
    const std::string nested = NetGatewayIdentity::dataPath(real, "nested");
    const std::string alias = NetGatewayIdentity::dataPath(parent, "alias");
    if (mkdir(real.c_str(), 0700) != 0)
    {
        return false;
    }
    const bool createdNested = mkdir(nested.c_str(), 0700) == 0;
    const bool linked = createdNested && symlink("real/nested", alias.c_str()) == 0;
    const std::string expected = NetGatewayIdentity::dataPath(real, "first");
    bool correct = false;
    if (linked)
    {
        const std::string bound = GatewayDataDirectory(alias + "/../first/node/");
        correct = bound == expected + "/node" && GatewayStopPathConflicts(expected, bound) == 1 &&
            NetGatewayIdentity::dataPath(bound, "nodes.cache") == expected + "/node/nodes.cache";
    }
    const bool removedLink = !linked || unlink(alias.c_str()) == 0;
    const bool removedNested = !createdNested || rmdir(nested.c_str()) == 0;
    const bool removedReal = rmdir(real.c_str()) == 0;
    return correct && removedLink && removedNested && removedReal;
}
#endif

/** 核对缓存正式路径最长 4059 字节的协议 3 原子写入边界
@param [in] parent 本轮已存在的独有绝对目录
@return 替换命令在边界内到达拒绝型租约替身，越界在租约前被拒绝；协议 2 不使用缓存
*/
static bool GatewayTestCachePathLimit(const std::string& parent)
{
    // 文件后端限 4096 字节，临时叶名追加 ".tmp." 和 32 位十六进制随机数。
    const size_t directoryBytes = 4059 - std::strlen("/nodes.cache");
    if (parent.size() + 2 > directoryBytes)
    {
        return false;
    }
    std::string directory = parent;
    const std::string component = "/" + std::string(63, 'a');
    while (directory.size() + component.size() + 2 <= directoryBytes)
    {
        directory += component;
    }
    directory += '/';
    directory.resize(directoryBytes, 'b');
    NetServerManager& manager = NetServerManager::instance();
    // 同一替换命令在界内应到达拒绝型租约，越界的协议 3 应在参数阶段返回。
    const auto check = [&](const char* protocol, const std::string& path, bool rejected)
    {
        const uint32_t before = g_testLeaseCalls;
        const int status = manager.init({"--replace", protocol, "--listen=127.0.0.1", "--port=0", "--identity-directory=" + path});
        return manager.uninit() && status == (rejected ? 2 : 1) && g_testLeaseCalls - before == (rejected ? 0U : 1U);
    };
    return check("--protocol=3", directory, false) && check("--protocol=3", directory + "c", true) &&
        check("--protocol=2", directory + "c", false);
}

/** 在独有临时目录核对启动路径或签发失败后的状态与清理
@param [in] checkPaths true 检查路径，false 检查签发失败
@return 符合对应预期且目录已清理时为 true
*/
static bool CheckGatewayIdentityDirectory(bool checkPaths)
{
    NetGatewayConfiguration config;
    const std::string token = CSystem::uuid(0);
    if (token.empty())
    {
        return false;
    }
    config.m_identityDirectory = CSystem::joinPath(CSystem::canonicalPathUtf8(".", true, true), "ServerIdentity-" + token);
#ifdef _WIN32
    const std::wstring directory = CStringManager::Utf8ToUnicode(config.m_identityDirectory);
    if (!CreateDirectoryW(directory.c_str(), nullptr))
    {
        return false;
    }
#else
    if (mkdir(config.m_identityDirectory.c_str(), 0700) != 0)
    {
        return false;
    }
#endif
    bool distinct = true;
    if (checkPaths)
    {
        distinct = GatewayTestCachePathLimit(config.m_identityDirectory);
        NetServerManager& manager = NetServerManager::instance();
        const std::string identity = "--identity-directory=" + config.m_identityDirectory;
        for (const char* leaf : { "identity.dat", "nodes.cache" })
        {
            const std::string marker = NetGatewayIdentity::dataPath(config.m_identityDirectory, leaf);
            const int status = manager.init({ "--listen=127.0.0.1", "--port=0", identity, "--stop-file=" + marker });
            distinct = manager.uninit() && status == 2 && !CSystem::DirOrFileExist(marker) && distinct;
        }
        const std::string child = NetGatewayIdentity::dataPath(config.m_identityDirectory, "new-directory");
        const int parentStatus = manager.init({ "--listen=127.0.0.1", "--port=0",
            "--identity-directory=" + NetGatewayIdentity::dataPath(child, "gateway"), "--stop-file=" + child });
        distinct = manager.uninit() && parentStatus == 2 && !CSystem::DirOrFileExist(child) && distinct;
        distinct = GatewayTestPathAlias(config.m_identityDirectory, "nodes.cache", "NODES.CACHE", true) && distinct;
        distinct = GatewayTestPathAlias(config.m_identityDirectory, "Gateway", "gateway", false) && distinct;
        distinct = GatewayTestPathAlias(config.m_identityDirectory, "\xc3\x89gateway", "\xc3\xa9gateway", false) && distinct;
        // U+00E9 与 e + U+0301 由当前数据卷决定是否等价。
        distinct = GatewayTestPathAlias(config.m_identityDirectory, "\xc3\xa9gateway", "e\xcc\x81gateway", false) && distinct;
        const std::string relative = "ServerIdentity-" + token;
        distinct = GatewayDataDirectory(relative) == CSystem::canonicalPathUtf8(config.m_identityDirectory, true, true) && distinct;
#ifdef _WIN32
        for (const char* stream : { "identity.dat::$DATA", "nodes.cache::$DATA", "file:extra" })
        {
            const std::string path = NetGatewayIdentity::dataPath(config.m_identityDirectory, stream);
            const int result = manager.init({"--replace", "--listen=127.0.0.1", "--port=0", identity, "--stop-file=" + path});
            distinct = manager.uninit() && result == 2 && GatewayStopFileState(path) == -1 && distinct;
        }
        distinct = GatewayTestDosAliases(config.m_identityDirectory) && distinct;
        distinct = GatewayTestExtendedDirectory(config.m_identityDirectory) && distinct;
#else
        distinct = GatewayTestSymlinkParent(config.m_identityDirectory) && distinct;
        const std::string special = NetGatewayIdentity::dataPath(config.m_identityDirectory, "name\\");
        if (mkdir(special.c_str(), 0700) != 0)
        {
            distinct = false;
        }
        else
        {
            const std::string cache = NetGatewayIdentity::dataPath(GatewayDataDirectory(special), "nodes.cache");
            distinct = cache == special + "/nodes.cache" && distinct;
            distinct = (rmdir(special.c_str()) == 0) && distinct;
        }
#endif
    }
    else
    {
        distinct = LoadGatewayIdentity(config) == 1 && config.m_privateKey.empty() && config.m_certificate.empty();
    }
    // 仅空目录可以删除，同时验证拒绝签发没有遗留身份或临时密钥文件。
#ifdef _WIN32
    const bool removed = RemoveDirectoryW(directory.c_str()) != 0;
#else
    const bool removed = rmdir(config.m_identityDirectory.c_str()) == 0;
#endif
    return distinct && removed;
}

bool NetServerConfigurationTest::pathAliases()
{
    return CheckGatewayIdentityDirectory(true);
}

bool NetServerConfigurationTest::signerFailure()
{
    return CheckGatewayIdentityDirectory(false);
}