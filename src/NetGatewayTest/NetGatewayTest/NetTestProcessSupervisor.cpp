#include "NetTestProbeCatalog.h"
#include "NetTestProcessSupervisor.h"
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#include <sys/proc.h>
#else
#include <dirent.h>
#endif
extern char** environ;

/** Create private pipe endpoints that cannot collide with target stdio actions.
@param [out] descriptors Close-on-exec descriptors, both at least three.
@return True on success; partial endpoints are closed and errno retained on failure.
*/
static bool CreateOwnedPipe(int* descriptors)
{
    if (pipe(descriptors) != 0)
    {
        return false;
    }
    for (int index = 0; index < 2; ++index)
    {
        if (descriptors[index] < 3)
        {
            const int raised = fcntl(descriptors[index], F_DUPFD_CLOEXEC, 3);
            if (raised >= 0)
            {
                close(descriptors[index]);
                descriptors[index] = raised;
            }
        }
        if (descriptors[index] < 3 || fcntl(descriptors[index], F_SETFD, FD_CLOEXEC) != 0)
        {
            const int error = errno;
            close(descriptors[0]);
            close(descriptors[1]);
            errno = error;
            return false;
        }
    }
    return true;
}

// This executable is test infrastructure, started via posix_spawn. It never runs
// C++ allocation, stdio, or library locks in a post-fork pre-exec child.
// It intentionally links only the platform C/C++ runtime: std::string formatting
// here avoids creating a production CStringManager/CSystem dependency.
/** Parse one unsigned decimal value without accepting signs or overflow.
@param [in] text Complete decimal text.
@param [out] value Parsed result.
@return True only for a nonempty valid number.
*/
static bool ParseNumber(const char* text, uint64_t& value)
{
    if (text == nullptr || *text == 0)
    {
        return false;
    }
    value = 0;
    for (const char* next = text; *next != 0; ++next)
    {
        if (*next < '0' || *next > '9' || value > (UINT64_MAX - static_cast<unsigned>(*next - '0')) / 10)
        {
            return false;
        }
        value = value * 10 + static_cast<unsigned>(*next - '0');
    }
    return true;
}

/** Verify an inherited writer still identifies the expected pipe.
@param [in] descriptor Open descriptor to inspect, never signal.
@param [in] device Expected fstat device.
@param [in] inode Expected fstat inode.
@return True only for the same writable FIFO.
*/
static bool WritablePipe(int descriptor, uint64_t device, uint64_t inode)
{
    struct stat information = {};
    const int flags = fcntl(descriptor, F_GETFL);
    return flags >= 0 && (flags & O_ACCMODE) == O_WRONLY && (flags & O_NONBLOCK) != 0 && fstat(descriptor, &information) == 0 &&
        S_ISFIFO(information.st_mode) && static_cast<uint64_t>(information.st_dev) == device &&
        static_cast<uint64_t>(information.st_ino) == inode;
}

/** Validate and retain the inherited descriptor identities before target spawn.
@param [in] text Comma-separated descriptor identities.
@param [out] descriptors Fixed 64-element destination.
@param [out] count Number of validated entries.
@return True only when the entire ancestry list is valid.
*/
static bool ReadAncestorPipes(const std::string& text, int* descriptors, size_t& count)
{
    count = 0;
    if (text.empty())
    {
        return true;
    }
    size_t begin = 0;
    while (begin < text.size())
    {
        const size_t end = text.find(',', begin);
        const std::string item = text.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
        const size_t first = item.find(':'), second = first == std::string::npos ? first : item.find(':', first + 1);
        uint64_t descriptor = 0, device = 0, inode = 0;
        if (++count > 64 || first == std::string::npos || second == std::string::npos ||
            !ParseNumber(item.substr(0, first).c_str(), descriptor) || descriptor < 3 || descriptor > 4095 ||
            !ParseNumber(item.substr(first + 1, second - first - 1).c_str(), device) ||
            !ParseNumber(item.substr(second + 1).c_str(), inode) ||
            !WritablePipe(static_cast<int>(descriptor), device, inode))
        {
            return false;
        }
        for (size_t index = 0; index + 1 < count; ++index)
        {
            if (descriptors[index] == static_cast<int>(descriptor))
            {
                return false;
            }
        }
        descriptors[count - 1] = static_cast<int>(descriptor);
        if (end == std::string::npos)
        {
            return true;
        }
        begin = end + 1;
    }
    return false;
}

// A failed inner supervisor must poison every ancestor observation before its
// descriptors close; otherwise EOF could masquerade as successful cleanup.
/** Mark all validated ancestor observations as failed without blocking.
@param [in] descriptors Validated nonblocking ancestor pipe writers.
@param [in] count Number of entries, at most 64.
*/
static void ReportAncestorFailure(const int* descriptors, size_t count)
{
    for (size_t index = 0; index < count; ++index)
    {
        ssize_t written;
        do
        {
            written = write(descriptors[index], "F", 1);
        }
        while (written < 0 && errno == EINTR);
    }
}

/** Send one complete local status record, retrying only interrupted writes.
@param [in] output Parent status pipe writer.
@param [in] kind Protocol state.
@param [in] value State-specific PID or exit status.
@param [in] error Zero or errno-style failure detail.
@return True only when every record byte was written.
*/
static bool WriteStatus(int output, uint32_t kind, int32_t value, int32_t error = 0)
{
    const NetTestSupervisorMessage record = { kNetTestSupervisorMagic, kind, value, error };
    const uint8_t* data = reinterpret_cast<const uint8_t*>(&record);
    size_t offset = 0;
    while (offset != sizeof(record))
    {
        const ssize_t written = write(output, data + offset, sizeof(record) - offset);
        if (written < 0 && errno == EINTR)
        {
            continue;
        }
        if (written <= 0)
        {
            return false;
        }
        offset += static_cast<size_t>(written);
    }
    return true;
}

// Read-only confirmation, never a source of PIDs to signal. The unreaped direct
// child pins group identity; root plus lifetime EOF alone is insufficient when a
// third-party child deliberately closes extra inherited descriptors.
/** Check only membership in the owned group after root exit and lifetime EOF.
@param [in] root Still-unreaped direct child and process-group ID.
@return Zero means no live additional member, one means live member, minus one unknown.
*/
static int GroupMembers(pid_t root)
{
#ifdef __APPLE__
    errno = 0;
    int required = proc_listpids(PROC_PGRP_ONLY, static_cast<uint32_t>(root), nullptr, 0);
    if (required < 0 || (required == 0 && errno != 0) || required > INT_MAX - 128 * static_cast<int>(sizeof(pid_t)))
    {
        return -1;
    }
    const int capacity = required + 128 * static_cast<int>(sizeof(pid_t));
    pid_t* ids = static_cast<pid_t*>(std::malloc(static_cast<size_t>(capacity)));
    if (ids == nullptr)
    {
        return -1;
    }
    errno = 0;
    const int received = proc_listpids(PROC_PGRP_ONLY, static_cast<uint32_t>(root), ids, capacity);
    int result = received < 0 || (received == 0 && errno != 0) || received % sizeof(pid_t) != 0 ? -1 : received >= capacity ? 1 : 0;
    for (int index = 0; result == 0 && index < received / static_cast<int>(sizeof(pid_t)); ++index)
    {
        if (ids[index] > 0 && ids[index] != root)
        {
            struct proc_bsdinfo information = {};
            const int bytes = proc_pidinfo(ids[index], PROC_PIDTBSDINFO, 0, &information, sizeof(information));
            if (bytes == static_cast<int>(sizeof(information)))
            {
                if (information.pbi_pgid == static_cast<uint32_t>(root) && information.pbi_status != SZOMB)
                {
                    result = 1;
                }
            }
            else if (bytes != 0 || errno != ESRCH)
            {
                result = -1;
            }
        }
    }
    std::free(ids);
    return result;
#else
    DIR* directory = opendir("/proc");
    if (directory == nullptr)
    {
        return -1;
    }
    int result = 0;
    errno = 0;
    for (;;)
    {
        struct dirent* entry = readdir(directory);
        if (entry == nullptr)
        {
            if (errno != 0)
            {
                result = -1;
            }
            break;
        }
        uint64_t pid = 0;
        if (!ParseNumber(entry->d_name, pid) || pid == static_cast<uint64_t>(root) || pid > INT_MAX)
        {
            errno = 0;
            continue;
        }
        char path[96];
        const int length = std::snprintf(path, sizeof(path), "/proc/%s/stat", entry->d_name);
        if (length <= 0 || static_cast<size_t>(length) >= sizeof(path))
        {
            result = -1;
            break;
        }
        const int file = open(path, O_RDONLY | O_CLOEXEC);
        if (file < 0)
        {
            if (errno == ENOENT || errno == ESRCH)
            {
                errno = 0;
                continue;
            }
            result = -1; break;
        }
        char data[4096];
        ssize_t bytes;
        do
        {
            bytes = read(file, data, sizeof(data) - 1);
        }
        while (bytes < 0 && errno == EINTR);
        const int readError = bytes < 0 ? errno : 0;
        close(file);
        if (bytes == 0 || readError == ESRCH || readError == ENOENT)
        {
            // A process can disappear between opening its proc entry and read.
            errno = 0;
            continue;
        }
        if (bytes < 0)
        {
            result = -1;
            break;
        }
        data[bytes] = 0;
        const char* suffix = std::strrchr(data, ')');
        char state = 0;
        long parent = 0, group = 0;
        if (suffix == nullptr || std::sscanf(suffix + 1, " %c %ld %ld", &state, &parent, &group) != 3)
        {
            result = -1;
            break;
        }
        if (group == root && state != 'Z' && state != 'X')
        {
            result = 1;
            break;
        }
        errno = 0;
    }
    if (closedir(directory) != 0)
    {
        result = -1;
    }
    return result;
#endif
}

/** Own one target process group and recursively drain cooperating test launchers.
@param [in] argc Full command line size.
@param [in] argv Control/status/log FDs, parent PID, then executable and arguments.
@return Zero only after proven cleanup, nonzero after invalid setup or bounded failure.
*/
static int Supervise(int argc, char** argv)
{
    uint64_t controlValue = 0, statusValue = 0, logValue = 0, ownerValue = 0;
    if (argc < 7 || !ParseNumber(argv[2], controlValue) || !ParseNumber(argv[3], statusValue) || !ParseNumber(argv[4], logValue) ||
        !ParseNumber(argv[5], ownerValue) || ownerValue <= 1 || ownerValue > INT_MAX ||
        controlValue < 3 || statusValue < 3 || logValue < 3 || controlValue > INT_MAX || statusValue > INT_MAX ||
        logValue > INT_MAX || controlValue == statusValue || controlValue == logValue || statusValue == logValue)
    {
        return 2;
    }
    const int control = static_cast<int>(controlValue), output = static_cast<int>(statusValue), log = static_cast<int>(logValue);
    struct sigaction originalPipe = {}, originalChild = {};
    if (sigaction(SIGPIPE, nullptr, &originalPipe) != 0 || sigaction(SIGCHLD, nullptr, &originalChild) != 0 ||
        originalChild.sa_handler == SIG_IGN || (originalChild.sa_flags & SA_NOCLDWAIT) != 0)
    {
        return 1;
    }
    struct sigaction ignored = {};
    ignored.sa_handler = SIG_IGN;
    sigemptyset(&ignored.sa_mask);
    if (sigaction(SIGPIPE, &ignored, nullptr) != 0)
    {
        return 1;
    }
    struct sigaction normal = {};
    normal.sa_handler = SIG_DFL;
    sigemptyset(&normal.sa_mask);
    if (sigaction(SIGCHLD, &normal, nullptr) != 0)
    {
        return 1;
    }
    const char* ancestors = std::getenv(kNetTestLifetimeEnv);
    const std::string inherited = ancestors == nullptr ? "" : ancestors;
    int ancestorDescriptors[64] = {};
    size_t ancestorCount = 0;
    if (!ReadAncestorPipes(inherited, ancestorDescriptors, ancestorCount))
    {
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, EINVAL);
        return 1;
    }
    if (ancestorCount >= 64)
    {
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, E2BIG);
        return 1;
    }
    if (fcntl(control, F_SETFD, FD_CLOEXEC) != 0 || fcntl(output, F_SETFD, FD_CLOEXEC) != 0 ||
        fcntl(log, F_SETFD, FD_CLOEXEC) != 0)
    {
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, errno);
        return 1;
    }
    int lifetime[2] = { -1, -1 };
    if (!CreateOwnedPipe(lifetime))
    {
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, errno);
        return 1;
    }
    if (fcntl(lifetime[0], F_SETFL, O_NONBLOCK) != 0 || fcntl(lifetime[1], F_SETFL, O_NONBLOCK) != 0)
    {
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, errno);
        return 1;
    }
    const int childLifetime = fcntl(lifetime[1], F_DUPFD_CLOEXEC, 3);
    struct stat lifetimeIdentity = {};
    if (childLifetime < 3 || childLifetime > 4095 || fstat(childLifetime, &lifetimeIdentity) != 0)
    {
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, errno == 0 ? EINVAL : errno);
        return 1;
    }
    const std::string tree = inherited + (inherited.empty() ? "" : ",") + std::to_string(childLifetime) + ":" +
        std::to_string(static_cast<uint64_t>(lifetimeIdentity.st_dev)) + ":" +
        std::to_string(static_cast<uint64_t>(lifetimeIdentity.st_ino));
    if (setenv(kNetTestLifetimeEnv, tree.c_str(), 1) != 0)
    {
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, errno);
        return 1;
    }
    posix_spawnattr_t attributes;
    posix_spawn_file_actions_t actions;
    int error = posix_spawnattr_init(&attributes);
    if (error != 0)
    {
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, error);
        return 1;
    }
    error = posix_spawn_file_actions_init(&actions);
    if (error != 0)
    {
        posix_spawnattr_destroy(&attributes);
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, error);
        return 1;
    }
    error = posix_spawnattr_setpgroup(&attributes, 0);
    sigset_t defaults;
    sigemptyset(&defaults);
    if (originalPipe.sa_handler != SIG_IGN)
    {
        sigaddset(&defaults, SIGPIPE);
    }
    if (error == 0)
    {
        error = posix_spawnattr_setsigdefault(&attributes, &defaults);
    }
    if (error == 0)
    {
        error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);
    }
    if (error == 0)
    {
        error = posix_spawn_file_actions_adddup2(&actions, log, STDOUT_FILENO);
    }
    if (error == 0)
    {
        error = posix_spawn_file_actions_adddup2(&actions, log, STDERR_FILENO);
    }
    if (error == 0)
    {
        error = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    }
    if (error == 0)
    {
        error = posix_spawn_file_actions_adddup2(&actions, lifetime[1], childLifetime);
    }
    pid_t root = 0;
    if (error == 0)
    {
        error = posix_spawn(&root, argv[6], &actions, &attributes, argv + 6, environ);
    }
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    close(log); close(lifetime[1]); close(childLifetime);
    if (error != 0)
    {
        close(lifetime[0]);
        WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, error);
        return 1;
    }

    bool cleaning = !WriteStatus(output, NET_TEST_SUPERVISOR_STARTED, static_cast<int32_t>(root));
    bool failed = false, exited = false, empty = false;
    std::chrono::steady_clock::time_point inspectAt;
    std::chrono::steady_clock::time_point cleanupEnd;
    // No throwing C++ operations occur after the target is created.
    // Platform enumeration may allocate through C APIs and reports failure explicitly.
    for (;;)
    {
        struct pollfd events[2] = { { cleaning ? -1 : control, POLLIN | POLLHUP, 0 }, { empty ? -1 : lifetime[0], POLLIN | POLLHUP, 0 } };
        const int observed = poll(events, 2, 10);
        if (observed < 0 && errno != EINTR)
        {
            failed = true;
            cleaning = true;
        }
        if ((events[0].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) != 0)
        {
            cleaning = true;
        }
        if (getppid() != static_cast<pid_t>(ownerValue))
        {
            cleaning = true;
        }
        char byte = 0;
        const ssize_t remaining = read(lifetime[0], &byte, 1);
        if (remaining == 0)
        {
            empty = true;
        }
        else if (remaining > 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
        {
            failed = true;
            cleaning = true;
        }
        if (!exited)
        {
            siginfo_t information = {};
            if (waitid(P_PID, static_cast<id_t>(root), &information, WEXITED | WNOHANG | WNOWAIT) != 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }
                // Lost ownership cannot be repaired by signaling a possibly reused PID.
                WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, errno);
                ReportAncestorFailure(ancestorDescriptors, ancestorCount);
                return 1;
            }
            if (information.si_pid == root)
            {
                exited = true;
                const int32_t code = information.si_code == CLD_EXITED ? information.si_status : -information.si_status;
                if (!WriteStatus(output, NET_TEST_SUPERVISOR_EXITED, code))
                {
                    cleaning = true;
                }
                if (code != 0)
                {
                    cleaning = true;
                }
            }
        }
        if (exited && empty && std::chrono::steady_clock::now() >= inspectAt)
        {
            inspectAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
            const int members = GroupMembers(root);
            if (members < 0)
            {
                failed = true;
                cleaning = true;
            }
            if (members == 0)
            {
                int status = 0;
                pid_t reaped;
                do
                {
                    reaped = waitpid(root, &status, 0);
                }
                while (reaped < 0 && errno == EINTR);
                if (reaped != root)
                {
                    failed = true;
                }
                close(lifetime[0]); close(control);
                if (failed)
                {
                    ReportAncestorFailure(ancestorDescriptors, ancestorCount);
                }
                WriteStatus(output, failed ? NET_TEST_SUPERVISOR_FAILED : NET_TEST_SUPERVISOR_DRAINED, 0, failed ? EIO : 0);
                return failed ? 1 : 0;
            }
        }
        if (cleaning)
        {
            if (cleanupEnd == std::chrono::steady_clock::time_point())
            {
                cleanupEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            }
            if (kill(-root, SIGKILL) != 0 && errno != ESRCH)
            {
                failed = true;
            }
            if (std::chrono::steady_clock::now() >= cleanupEnd)
            {
                // No further signal is sent after releasing the unreaped root.
                // A kernel/process-observation failure is bounded and propagated,
                // never converted to DRAINED by EOF in a containing supervisor.
                ReportAncestorFailure(ancestorDescriptors, ancestorCount);
                WriteStatus(output, NET_TEST_SUPERVISOR_FAILED, 0, ETIMEDOUT);
                return 1;
            }
        }
    }
}

// Deliberately misbehaving test fixture: its direct child acknowledges readiness
// and remains alive after the root returns zero. No crash/assert/abort is used.
/** Leave one acknowledged live descendant for negative ownership tests.
@param [in] executable This helper's executable path, including an owned fixture alias.
@return Zero after child readiness, nonzero after setup failure.
*/
static int OrphanProbe(const char* executable)
{
    int ready[2];
    if (pipe(ready) != 0 || fcntl(ready[0], F_SETFD, FD_CLOEXEC) != 0)
    {
        return 1;
    }
    const std::string descriptor = std::to_string(ready[1]);
    char* arguments[] = { const_cast<char*>(executable), const_cast<char*>("--probe-wait"),
        const_cast<char*>(descriptor.c_str()), nullptr };
    pid_t child = 0;
    const int error = posix_spawn(&child, executable, nullptr, nullptr, arguments, environ);
    close(ready[1]);
    if (error != 0)
    {
        close(ready[0]);
        return 1;
    }
    struct pollfd event = { ready[0], POLLIN, 0 };
    char acknowledgment = 0;
    const bool acknowledged = poll(&event, 1, 5000) > 0 && read(ready[0], &acknowledgment, 1) == 1 && acknowledgment == 'R';
    close(ready[0]);
    return acknowledged ? 0 : 1;
}

/** Execute explicit reverse-test fixtures, without entering gateway production code.
@param [in] argc Full command line size.
@param [in] argv Fixture mode, ready FD or report path.
@return Fixture exit code; two for unsupported arguments.
*/
static int RunProbe(int argc, char** argv)
{
    if (argc == 3 && std::strcmp(argv[1], "--probe-wait") == 0)
    {
        uint64_t descriptor = 0;
        if (!ParseNumber(argv[2], descriptor) || descriptor < 3 || descriptor > INT_MAX)
        {
            return 2;
        }
        if (write(static_cast<int>(descriptor), "R", 1) != 1)
        {
            return 1;
        }
        close(static_cast<int>(descriptor));
        std::puts("PROCESS_PROBE_READY"); std::fflush(stdout);
        poll(nullptr, 0, 30000);
        std::puts("PROCESS_PROBE_COMPLETED");
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--probe-orphan") == 0)
    {
        return OrphanProbe(argv[0]);
    }
    if (argc == 2 && std::strcmp(argv[1], "--list") == 0)
    {
#ifdef __APPLE__
        const bool macos = true;
#else
        const bool macos = false;
#endif
        const std::string listing = NetTestProbeCatalog::listing(macos);
        return std::fwrite(listing.data(), 1, listing.size(), stdout) == listing.size() &&
            std::fflush(stdout) == 0 ? 0 : 1;
    }
    if (argc == 3 && std::strcmp(argv[1], "--all") == 0 && std::strncmp(argv[2], "--report=", 9) == 0)
    {
        const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
        const int result = OrphanProbe(argv[0]);
        if (result != 0)
        {
            return result;
        }
        const long long duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
#ifdef __APPLE__
        const bool macos = true;
#else
        const bool macos = false;
#endif
        const std::string csv = NetTestProbeCatalog::report(macos, static_cast<uint64_t>(duration));
        const int file = open(argv[2] + 9, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (file < 0)
        {
            return 1;
        }
        FILE* report = fdopen(file, "w");
        if (report == nullptr)
        {
            close(file);
            return 1;
        }
        // A syntactically valid PASS report is negative input to the real batch
        // checker, never a benchmark result or evidence that this fixture passed.
        const bool written = std::fwrite(csv.data(), 1, csv.size(), report) == csv.size();
        const bool closed = std::fclose(report) == 0;
        return written && closed ? 0 : 1;
    }
    return 2;
}

/** Standalone test helper entry; module main functions remain unchanged.
@param [in] argc Full command line size.
@param [in] argv Supervisor protocol or explicit fixture arguments.
@return Supervisor/fixture exit status, one for allocation failure before spawn.
*/
int main(int argc, char** argv)
{
    try
    {
        return argc > 1 && std::strcmp(argv[1], "--supervise") == 0 ? Supervise(argc, argv) : RunProbe(argc, argv);
    }
    catch (...)
    {
        return 1;
    }
}