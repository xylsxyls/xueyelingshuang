#include "CDump.h"
#include <exception>
#ifdef _WIN32
#include "mdump.h"
#elif defined(__APPLE__) || defined(__ANDROID__)
#define CDUMP_POSIX_REPORT
#include <sys/ucontext.h>
#elif defined(__linux__) && defined(__GLIBC__) && !defined(__EMSCRIPTEN__)
#define CDUMP_LINUX_BACKEND
#include <execinfo.h>
#include <sys/ucontext.h>
#endif

#if defined(CDUMP_LINUX_BACKEND) || defined(CDUMP_POSIX_REPORT)
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if ATOMIC_INT_LOCK_FREE != 2
#error CDump signal handlers require lock-free native unsigned atomics
#endif
#ifdef CDUMP_LINUX_BACKEND
// 空闲时可以申请安装；准备路径期间回调不得读取；路径发布后才开始安装系统处理器。
static const unsigned kAvailable = 0, kPreparing = 1, kArmed = 2;
static std::atomic<unsigned> s_registration(kAvailable);
// 仅统计正在复制路径的处理器。部分安装回滚后，重试不得覆盖仍在读取的前缀。
static std::atomic<unsigned> s_prefixReaders(0);
static char s_prefix[PATH_MAX] = {};
#endif

/** 向文件写完一个连续字节段，中断后继续
@param [in] fd 本次日志的文件描述符
@param [in] data 输入字节
@param [in] size 剩余字节数
@return 是否完整写入
*/
static bool WriteBytes(int fd, const char* data, size_t size)
{
    while (size != 0)
    {
        const ssize_t count = write(fd, data, size);
        if (count < 0 && errno == EINTR)
        {
            continue;
        }
        if (count <= 0)
        {
            return false;
        }
        data += count;
        size -= static_cast<size_t>(count);
    }
    return true;
}

/** 将非负整数追加到调用者的缓冲区，不依赖区域设置或堆分配
@param [in,out] out 至少还有 32 字节的写入位置
@param [in] value 无符号数值
@param [in] base 十进制或十六进制
@return 下一可写位置
*/
static char* AppendNumber(char* out, uint64_t value, unsigned base)
{
    char reverse[32];
    size_t size = 0;
    do
    {
        reverse[size++] = "0123456789abcdef"[value % base];
        value /= base;
    } while (value != 0);
    while (size != 0)
    {
        *out++ = reverse[--size];
    }
    return out;
}

/** 从内核交付的故障线程上下文取指令地址
@param [in] context 信号处理器借用的 ucontext
@return 故障指令地址，缺少可识别上下文时为零
*/
static uintptr_t FaultPC(void* context)
{
    const ucontext_t* state = static_cast<const ucontext_t*>(context);
    if (!state)
    {
        return 0;
    }
#ifdef __APPLE__
    if (!state->uc_mcontext)
    {
        return 0;
    }
#if defined(__aarch64__) || defined(__arm64__)
#ifdef __darwin_arm_thread_state64_get_pc
    return __darwin_arm_thread_state64_get_pc(state->uc_mcontext->__ss);
#else
    return state->uc_mcontext->__ss.__pc;
#endif
#elif defined(__x86_64__)
    return state->uc_mcontext->__ss.__rip;
#endif
#elif defined(__aarch64__)
    return state->uc_mcontext.pc;
#elif defined(__arm__)
    return state->uc_mcontext.arm_pc;
#elif defined(__x86_64__)
    return state->uc_mcontext.gregs[REG_RIP];
#elif defined(__i386__)
    return state->uc_mcontext.gregs[REG_EIP];
#endif
    return 0;
}

/** 判断是否为内核报告的同步故障，排除用户投递和 ARM64 异步标记故障
@param [in] info 内核提供的信号信息，可为空
@return 是否按同步故障解释上下文和访存地址
*/
static bool HasFaultCode(const siginfo_t* info)
{
    if (!info || info->si_code <= 0)
    {
        return false;
    }
#ifdef __APPLE__
    // Darwin 的用户态投递代码从 SI_USER 起，机器异常代码较小。
    return info->si_code < SI_USER;
#elif defined(CDUMP_LINUX_BACKEND) && defined(__aarch64__)
    // Linux UAPI 固定为 8；旧 glibc 头可能还未声明 SEGV_MTEAERR。
    const int kAsyncTagFault = 8;
    return info->si_signo != SIGSEGV || info->si_code != kAsyncTagFault;
#else
    return true;
#endif
}

/** 先提交信号、原因及故障指令地址
@param [in] fd 已打开的独占报告文件
@param [in] number 信号号
@param [in] info 信号原因及适用时的访存地址
@param [in] context 内核保存的故障线程上下文
*/
static void WriteSignalHeader(int fd, int number, siginfo_t* info, void* context)
{
    char report[192] = "signalNum = ";
    char* p = AppendNumber(report + 12, static_cast<unsigned>(number), 10);
    const char codeLabel[] = "\nsi_code = ";
    memcpy(p, codeLabel, sizeof(codeLabel) - 1);
    p += sizeof(codeLabel) - 1;
    const int code = info ? info->si_code : 0;
    if (code < 0)
    {
        *p++ = '-';
    }
    p = AppendNumber(p, code < 0 ? 0u - static_cast<unsigned>(code) : static_cast<unsigned>(code), 10);
    if ((number == SIGSEGV || number == SIGBUS) && HasFaultCode(info))
    {
        const char addrLabel[] = "\nfault_address = 0x";
        memcpy(p, addrLabel, sizeof(addrLabel) - 1);
        p = AppendNumber(p + sizeof(addrLabel) - 1, reinterpret_cast<uintptr_t>(info->si_addr), 16);
    }
    const char pcLabel[] = "\npc = 0x";
    memcpy(p, pcLabel, sizeof(pcLabel) - 1);
    p = AppendNumber(p + sizeof(pcLabel) - 1, FaultPC(context), 16);
    *p++ = '\n';
    if (WriteBytes(fd, report, p - report))
    {
        fsync(fd);
    }
}
#endif

#ifdef CDUMP_LINUX_BACKEND
/** 写信号、回溯地址和当时的模块映射，符号解析留给离线诊断
@param [in] number 本次收到的 SIGSEGV 或 SIGABRT
@param [in] info 内核提供的信号原因及故障地址
@param [in] context 内核保存的故障线程上下文
*/
static void WriteLinuxReport(int number, siginfo_t* info, void* context)
{
    char path[PATH_MAX];
    s_prefixReaders.fetch_add(1);
    if (s_registration.load() == kPreparing)
    {
        s_prefixReaders.fetch_sub(1);
        return;
    }
    const size_t prefixSize = strlen(s_prefix);
    memcpy(path, s_prefix, prefixSize);
    s_prefixReaders.fetch_sub(1);
    char* tail = AppendNumber(path + prefixSize, static_cast<uint64_t>(getpid()), 10);
    *tail++ = '_';
    tail = AppendNumber(tail, static_cast<uint64_t>(time(nullptr)), 10);
    *tail++ = '_';
    tail = AppendNumber(tail, static_cast<unsigned>(number), 10);
    memcpy(tail, ".log", 5);
    const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0)
    {
        WriteSignalHeader(fd, number, info, context);
        char line[96];
        void* frames[128];
        const int count = backtrace(frames, 128);
        memcpy(line, "backtrace() returned ", 21);
        char* end = AppendNumber(line + 21, static_cast<unsigned>(count), 10);
        memcpy(end, " addresses\n", 11);
        WriteBytes(fd, line, end - line + 11);
        for (int i = 0; i < count; ++i)
        {
            line[0] = '#';
            end = AppendNumber(line + 1, static_cast<unsigned>(i), 10);
            memcpy(end, " 0x", 3);
            end = AppendNumber(end + 3, reinterpret_cast<uintptr_t>(frames[i]), 16);
            *end++ = '\n';
            WriteBytes(fd, line, end - line);
        }
        // 保留系统返回的模块名与符号偏移；文件及行号由匹配的符号离线解释
        if (count > 0)
        {
            backtrace_symbols_fd(frames, count, fd);
        }
        const int maps = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
        if (maps >= 0)
        {
            WriteBytes(fd, "/proc/self/maps\n", 16);
            char chunk[1024];
            ssize_t size;
            while ((size = read(maps, chunk, sizeof(chunk))) != 0)
            {
                if (size < 0 && errno == EINTR)
                {
                    continue;
                }
                if (size < 0 || !WriteBytes(fd, chunk, static_cast<size_t>(size)))
                {
                    break;
                }
            }
            close(maps);
        }
        close(fd);
    }
}

/** 尝试写报告，再继续当前线程的默认信号处置，包括目录暂不可读或写盘失败时
@param [in] number SIGSEGV 或 SIGABRT
@param [in] info 内核交付的信号信息
@param [in] context 内核保存的故障线程上下文
*/
static void DumpSignal(int number, siginfo_t* info, void* context)
{
    const int savedError = errno;
    WriteLinuxReport(number, info, context);
    // SA_RESETHAND 已复位。异步事件没有可重新执行的故障指令，须补投到本线程。
    if (number == SIGABRT || !HasFaultCode(info))
    {
        raise(number);
    }
    errno = savedError;
}

/** 冻结输出目录、预热回溯并安装两个一次性信号处理器
@param [in] directory 原生路径字节，空串选择可执行文件目录
@return 两个处理器均安装成功时返回 true
*/
static bool InstallLinuxDump(const std::string& directory)
{
    if (s_registration.load() != kAvailable)
    {
        return false;
    }
    char image[PATH_MAX];
    const ssize_t size = readlink("/proc/self/exe", image, sizeof(image));
    if (size <= 0 || static_cast<size_t>(size) >= sizeof(image))
    {
        return false;
    }
    const std::string exe(image, static_cast<size_t>(size));
    const size_t slash = exe.rfind('/');
    if (slash == std::string::npos)
    {
        return false;
    }
    const std::string dir = directory.empty() ? exe.substr(0, slash + 1) : directory;
    char canonical[PATH_MAX];
    struct stat info = {};
    if (!realpath(dir.c_str(), canonical) || stat(canonical, &info) != 0 ||
        !S_ISDIR(info.st_mode))
    {
        return false;
    }
    const std::string prefix = std::string(canonical) + "/core-file_" + exe.substr(slash + 1) + "_";
    // PID、时间、信号号、两个下划线及扩展名均须能完整追加
    if (prefix.size() + 64 > sizeof(s_prefix) || exe.size() - slash - 1 + 74 > NAME_MAX)
    {
        return false;
    }
    void* frame;
    backtrace(&frame, 1);
    struct sigaction action = {};
    struct sigaction previous = {};
    action.sa_sigaction = DumpSignal;
    action.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigemptyset(&action.sa_mask);
    sigaddset(&action.sa_mask, SIGABRT);
    sigaddset(&action.sa_mask, SIGSEGV);
    unsigned expected = kAvailable;
    if (!s_registration.compare_exchange_strong(expected, kPreparing))
    {
        return false;
    }
    // 两个原子量使用顺序一致次序：旧回调已退出复制区，或会看到新发布后的完整前缀。
    if (s_prefixReaders.load() != 0)
    {
        s_registration.store(kAvailable);
        return false;
    }
    memcpy(s_prefix, prefix.c_str(), prefix.size() + 1);
    s_registration.store(kArmed);
    if (sigaction(SIGSEGV, &action, &previous) != 0)
    {
        s_registration.store(kAvailable);
        return false;
    }
    if (sigaction(SIGABRT, &action, nullptr) != 0)
    {
        sigaction(SIGSEGV, &previous, nullptr);
        s_registration.store(kAvailable);
        return false;
    }
    return true;
}
#endif

#ifdef CDUMP_POSIX_REPORT
#if ATOMIC_POINTER_LOCK_FREE != 2
#error CDump signal forwarding requires lock-free native pointers
#endif
// 原处理器的调用方式由安装到内核的回调决定。忽略的信号保留原处置。
typedef void (*SimpleHandler)(int);
typedef void (*InfoHandler)(int, siginfo_t*, void*);
static const int kSignals[] = { SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGFPE };
static const size_t kSignalCount = sizeof(kSignals) / sizeof(kSignals[0]);
static std::atomic<SimpleHandler> s_simple[kSignalCount] = {};
static std::atomic<InfoHandler> s_info[kSignalCount] = {};
// 注册成功后目录描述符驻留至进程退出，切换工作目录不会改变输出位置。
static std::atomic<int> s_reportDirectory(-1);
static std::atomic_flag s_installing = ATOMIC_FLAG_INIT;
// 同秒、同进程的报告使用不同序号，不覆盖已经写好的文件。
static std::atomic<unsigned> s_reportSerial(0);

/** 在调用原处理器前，用预先打开的目录和栈缓冲区写出本次信号的基本报告
@param [in] number 信号号
@param [in] info 原始信号信息
@param [in] context 原始故障线程上下文
*/
static void WritePosixReport(int number, siginfo_t* info, void* context)
{
    const int directory = s_reportDirectory.load();
    if (directory < 0)
    {
        return;
    }
    char name[96] = "core-file_";
    char* p = AppendNumber(name + 10, static_cast<unsigned>(getpid()), 10);
    *p++ = '_';
    p = AppendNumber(p, static_cast<uint64_t>(time(nullptr)), 10);
    *p++ = '_';
    p = AppendNumber(p, s_reportSerial.fetch_add(1), 10);
    memcpy(p, ".log", 5);
    const int fd = openat(directory, name, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
    {
        return;
    }
    WriteSignalHeader(fd, number, info, context);
    close(fd);
}

/** 写报告并恢复故障前的 errno，返回该信号在原处理器表中的位置
@param [in] number 信号号
@param [in] info 原始信号原因及地址
@param [in] context 故障线程借用的上下文
@return 信号下标，不匹配时为 kSignalCount
*/
static size_t RecordSignal(int number, siginfo_t* info, void* context)
{
    const int savedError = errno;
    WritePosixReport(number, info, context);
    errno = savedError;
    for (size_t i = 0; i < kSignalCount; ++i)
    {
        if (number == kSignals[i])
        {
            return i;
        }
    }
    return kSignalCount;
}

/** 写报告后使默认处置在同一故障线程继续生效
@param [in] number 信号号
@param [in] info 内核信号信息
@param [in] context 原始线程上下文
*/
static void ReportDefault(int number, siginfo_t* info, void* context)
{
    RecordSignal(number, info, context);
    // 某些信号和 Android 的信号链不会自动复位，避免再次进入自己的回调。
    struct sigaction current = {};
    if (sigaction(number, nullptr, &current) == 0 && (current.sa_flags & SA_SIGINFO) &&
        current.sa_sigaction == ReportDefault)
    {
        struct sigaction original = {};
        original.sa_handler = SIG_DFL;
        sigemptyset(&original.sa_mask);
        sigaction(number, &original, nullptr);
    }
    bool repeats = info && ((number == SIGSEGV && (info->si_code == SEGV_MAPERR || info->si_code == SEGV_ACCERR)) ||
        (number == SIGBUS && (info->si_code == BUS_ADRALN || info->si_code == BUS_ADRERR || info->si_code == BUS_OBJERR)) ||
        ((number == SIGILL || number == SIGFPE) && HasFaultCode(info)));
#ifdef SEGV_MTESERR
    if (number == SIGSEGV && info && info->si_code == SEGV_MTESERR)
    {
        repeats = true;
    }
#endif
    if (!repeats)
    {
        raise(number);
    }
}

/** 写报告后调用宿主原有的单参数信号处理器
@param [in] number 信号号
@param [in] info 内核信号信息
@param [in] context 原始线程上下文
*/
static void ReportSimple(int number, siginfo_t* info, void* context)
{
    const size_t index = RecordSignal(number, info, context);
    if (index < kSignalCount)
    {
        s_simple[index].load()(number);
    }
}

/** 写报告后按原地址转发内核数据给宿主的三参数处理器
@param [in] number 信号号
@param [in] info 原始信号信息
@param [in] context 原始线程上下文
*/
static void ReportWithInfo(int number, siginfo_t* info, void* context)
{
    const size_t index = RecordSignal(number, info, context);
    if (index < kSignalCount)
    {
        s_info[index].load()(number, info, context);
    }
}

/** 验证目录并安装报告处理器，安装失败时恢复已改的信号
@param [in] directory 已存在的可写目录；空串按平台选择默认位置
@return 当前调用成功安装至少一个处理器时为 true，竞争者直接返回 false
*/
static bool InstallPosixReport(const std::string& directory)
{
    if (s_reportDirectory.load() >= 0)
    {
        return false;
    }
    const char* path = directory.empty() ? getenv("TMPDIR") : directory.c_str();
#ifdef __ANDROID__
    const char* fallback = ".";
#else
    const char* fallback = "/tmp";
#endif
    const int fd = open(path && *path ? path : fallback, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
    {
        return false;
    }
    if (faccessat(fd, ".", W_OK | X_OK, 0) != 0 || s_installing.test_and_set())
    {
        close(fd);
        return false;
    }
    struct sigaction previous[kSignalCount] = {};
    bool modified[kSignalCount] = {};
    size_t installed = 0, i = 0;
    for (; i < kSignalCount; ++i)
    {
        if (sigaction(kSignals[i], nullptr, &previous[i]) != 0)
        {
            break;
        }
        struct sigaction action = previous[i];
        if (action.sa_handler == SIG_IGN)
        {
            continue;
        }
        if (action.sa_handler == SIG_DFL)
        {
            action.sa_flags |= SA_RESETHAND;
            action.sa_sigaction = ReportDefault;
        }
        else if (action.sa_flags & SA_SIGINFO)
        {
            s_info[i].store(action.sa_sigaction);
            action.sa_sigaction = ReportWithInfo;
        }
        else
        {
            s_simple[i].store(action.sa_handler);
            action.sa_sigaction = ReportSimple;
        }
        action.sa_flags |= SA_SIGINFO | SA_ONSTACK;
        if (sigaction(kSignals[i], &action, nullptr) != 0)
        {
            break;
        }
        modified[i] = true;
        ++installed;
    }
    if (i == kSignalCount && installed != 0)
    {
        s_reportDirectory.store(fd);
        return true;
    }
    while (i > 0)
    {
        --i;
        if (modified[i])
        {
            sigaction(kSignals[i], &previous[i], nullptr);
        }
    }
    close(fd);
    s_installing.clear();
    return false;
}
#endif

bool CDump::declareDumpFile(const std::string& dumpFileDir)
{
#if defined(_WIN32) || defined(CDUMP_LINUX_BACKEND) || defined(CDUMP_POSIX_REPORT)
    try
    {
        if (dumpFileDir.find('\0') != std::string::npos)
        {
            return false;
        }
#ifdef _WIN32
        return InstallWindowsDump(dumpFileDir);
#elif defined(CDUMP_POSIX_REPORT)
        return InstallPosixReport(dumpFileDir);
#else
        return InstallLinuxDump(dumpFileDir);
#endif
    }
    catch (const std::exception&)
    {
        // 路径等准备数据在申请安装资格前分配，失败后仍可重试。
        return false;
    }
#else
    (void)dumpFileDir;
    return false;
#endif
}

// 用法示例：宿主启动时注册一次，记录诊断是否可用，然后继续启动业务
// #include <cstdio>
// int main()
// {
//     const bool installed = CDump::declareDumpFile(".");
//     std::puts(installed ? "CDump registered" : "CDump registration unavailable");
//     return 0;
// }