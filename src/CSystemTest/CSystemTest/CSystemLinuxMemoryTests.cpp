#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace
{
/** 一次 Linux 内存查询的输入和独立预期；仅文件和页计数由夹具提供。 */
struct LinuxMemoryFixture
{
    const char* name;            // 失败时输出的场景名
    const char* policy;          // overcommit_memory 内容，空指针表示不可读
    const char* meminfo;         // meminfo 内容，空指针表示不可读
    long totalPages;             // sysconf 的物理总页数，负数表示失败
    long freePages;              // sysconf 的可用页数，负数表示失败
    bool expectFour;             // 四参数查询的预期返回值
    uint64_t total;              // 物理查询成功时预期的总字节数
    uint64_t available;          // 物理查询成功时预期的可用字节数
    uint64_t commit;             // 四参数查询预期的提交字节数或未知哨兵
    bool expectThree;            // 三参数查询的预期返回值
    unsigned policyReads;        // 两个重载累计打开策略文件的次数

    /** 打开当前场景的只读内存流，未知路径和不可读字段返回空指针。 */
    FILE* fopen(const char* path, const char* mode)
    {
        const char* contents = nullptr;
        if (strcmp(path, "/proc/sys/vm/overcommit_memory") == 0)
        {
            ++policyReads;
            contents = policy;
        }
        else if (strcmp(path, "/proc/meminfo") == 0)
        {
            contents = meminfo;
        }
        if (!contents || strcmp(mode, "r") != 0)
        {
            return nullptr;
        }
        return fmemopen(const_cast<char*>(contents), strlen(contents), mode);
    }

    /** 返回 4 KiB 页大小或预设页数；未知的 sysconf 选择器返回 -1。 */
    long sysconf(int key) const
    {
        switch (key)
        {
        case _SC_PAGESIZE: return 4096;
        case _SC_PHYS_PAGES: return totalPages;
        case _SC_AVPHYS_PAGES: return freePages;
        default: return -1;
        }
    }

    // 编译库源码中的两个入口和共用实现，参数含义与 CSystem 的同名函数一致。
    bool queryMemoryAvailability(uint64_t&, uint64_t&, uint64_t&);
    bool queryMemoryAvailability(uint64_t&, uint64_t&, uint64_t&, uint64_t&);
    bool memoryAvailabilitySnapshot(uint64_t&, uint64_t&, uint64_t&, uint64_t*);
};

#include "CSystemLinuxMemorySource.inl"
}

/** 核对严格策略、页数回退和错误清零，并检查三个输出的调用无需读取提交策略。 */
int RunLinuxMemoryTests()
{
    const char* large = "MemTotal: 9000000 kB\nMemAvailable: 7000000 kB\nCommitLimit: 8000000 kB\nCommitted_AS: 6000000 kB\n";
    const char* physicalOnly = "MemAvailable: 16 kB\nMemTotal: 64 kB\n";
    LinuxMemoryFixture cases[] = {
        {"strict, above 4 GiB", "2", large, -1, -1, true, 9216000000ULL, 7168000000ULL, 2048000000ULL, true, 0},
        {"always overcommit", "1", large, -1, -1, true, 9216000000ULL, 7168000000ULL, UINT64_MAX, true, 0},
        {"heuristic overcommit", "0", large, -1, -1, true, 9216000000ULL, 7168000000ULL, UINT64_MAX, true, 0},
        {"policy unavailable", nullptr, physicalOnly, -1, -1, true, 65536, 16384, UINT64_MAX, true, 0},
        {"strict counters unavailable", "2", physicalOnly, -1, -1, false, 65536, 16384, 0, true, 0},
        {"old kernel", "0", "MemTotal: 64 kB\nMemFree: 4 kB\n", -1, 2, true, 65536, 8192, UINT64_MAX, true, 0},
        {"procfs unavailable", nullptr, nullptr, 16, 4, true, 65536, 16384, UINT64_MAX, true, 0},
        {"past limit", "2", "CommitLimit: 10 kB\nMemTotal: 64 kB\nCommitted_AS: 11 kB\nMemAvailable: 0 kB\n", -1, -1, true, 65536, 0, 0, true, 0},
        {"at limit", "2", "CommitLimit: 10 kB\nMemTotal: 64 kB\nCommitted_AS: 10 kB\nMemAvailable: 1 kB\n", -1, -1, true, 65536, 1024, 0, true, 0},
        {"wrong unit", "0", "MemTotal: 64 kB\nMemAvailable: 60 MB\n", 16, 3, true, 65536, 12288, UINT64_MAX, true, 0},
        {"overflow", "0", "MemTotal: 64 kB\nMemAvailable: 18014398509481984 kB\n", 16, 3, true, 65536, 12288, UINT64_MAX, true, 0},
        {"page count unavailable", nullptr, nullptr, -1, 4, false, 0, 0, 0, false, 0},
        {"invalid free page count", nullptr, nullptr, 16, 17, false, 0, 0, 0, false, 0}
    };
    for (auto& test : cases)
    {
        uint64_t total = 1, available = 2, virtualSpace = 3, commit = 4;
        const bool four = test.queryMemoryAvailability(total, available, virtualSpace, commit);
        if (four != test.expectFour || total != (four ? test.total : 0) ||
            available != (four ? test.available : 0) || virtualSpace != (four ? UINT64_MAX : 0) ||
            commit != test.commit || test.policyReads != 1)
        {
            fprintf(stderr, "FAIL Linux memory (4 outputs): %s\n", test.name);
            return 1;
        }
        total = available = virtualSpace = 1;
        const bool three = test.queryMemoryAvailability(total, available, virtualSpace);
        if (three != test.expectThree || total != test.total || available != test.available ||
            virtualSpace != (three ? UINT64_MAX : 0) || test.policyReads != 1)
        {
            fprintf(stderr, "FAIL Linux memory (3 outputs): %s\n", test.name);
            return 1;
        }
    }
    return 0;
}