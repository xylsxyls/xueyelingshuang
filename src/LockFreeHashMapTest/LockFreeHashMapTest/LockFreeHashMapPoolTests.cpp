#include "LockFreeHashMapPoolTests.h"
#include "LockFreeHashMapTestNothrowAllocation.inl"
#include "LockFreeHashMapTestThread.h"
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>
#include <thread>
#include <chrono>

LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<int64_t> LockFreeHashMapPoolTestValue::s_live(0);
std::atomic<bool> LockFreeHashMapPoolTestValue::s_throw(false);
LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<int64_t> LockFreeHashMapPoolTestValue::s_pause(-1);
std::atomic<bool> LockFreeHashMapPoolTestValue::s_entered(false);
std::atomic<bool> LockFreeHashMapPoolTestValue::s_resume(false);
bool LockFreeHashMapPoolTestAllocation::s_tracking = false;
LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<int64_t> LockFreeHashMapPoolTestAllocation::s_total(0);
LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<int64_t> LockFreeHashMapPoolTestAllocation::s_live(0);
LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<int64_t> LockFreeHashMapPoolTestAllocation::s_fail(-1);
std::atomic<bool> LockFreeHashMapPoolTestAllocation::s_failAll(false);
std::atomic<size_t> LockFreeHashMapPoolTestAllocation::s_failSize(0);
size_t LockFreeHashMapPoolTests::s_checks = 0;
size_t LockFreeHashMapPoolTests::s_failed = 0;

/** 统计实际成功的全局分配，故障只发生在测试显式开启的范围
@param [in] size 申请字节数
@return 已分配地址；故障以 bad_alloc 传到被测捕获边界
*/
void* operator new(size_t size)
{
    if (LockFreeHashMapPoolTestAllocation::s_tracking && LockFreeHashMapPoolTestAllocation::s_failAll.load())
    {
        throw std::bad_alloc();
    }
    size_t selectedSize = LockFreeHashMapPoolTestAllocation::s_failSize.load();
    int64_t remaining = LockFreeHashMapPoolTestAllocation::s_tracking && (selectedSize == 0 || selectedSize == size) ?
        LockFreeHashMapPoolTestAllocation::s_fail.load() : -1;
    if (remaining >= 0 && LockFreeHashMapPoolTestAllocation::s_fail.fetch_sub(1) == 0)
    {
        throw std::bad_alloc();
    }
    if (size > (std::numeric_limits<size_t>::max)() - 32)
    {
        throw std::bad_alloc();
    }
    unsigned char* result = static_cast<unsigned char*>(std::malloc(size + 32));
    if (result == nullptr)
    {
        throw std::bad_alloc();
    }
    result[0] = LockFreeHashMapPoolTestAllocation::s_tracking ? 1 : 0;
    if (result[0] != 0)
    {
        LockFreeHashMapPoolTestAllocation::s_total.fetch_add(1);
        LockFreeHashMapPoolTestAllocation::s_live.fetch_add(1);
    }
    return result + 32;
}

/** 数组申请使用相同计账
@param [in] size 字节数
@return 数组存储地址
*/
void* operator new[](size_t size)
{
    return ::operator new(size);
}

/** 对已成功分配的地址归还计账
@param [in] pointer 待释放地址，可为空
*/
// 计账头属于底层 malloc 块；保留分配器边界，避免将调用方 new 的载荷大小误当成整个底层块大小
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
void operator delete(void* pointer) throw()
{
    if (pointer != nullptr)
    {
        unsigned char* allocation = static_cast<unsigned char*>(pointer) - 32;
        if (allocation[0] != 0)
        {
            LockFreeHashMapPoolTestAllocation::s_live.fetch_sub(1);
        }
        std::free(allocation);
    }
}

/** 数组释放与数组申请配对
@param [in] pointer 待释放地址
*/
void operator delete[](void* pointer) throw()
{
    ::operator delete(pointer);
}

LockFreeHashMapPoolTestOwner::LockFreeHashMapPoolTestOwner() :
m_address(0),
m_active(false)
{

}

LockFreeHashMapPoolTestValue::LockFreeHashMapPoolTestValue(uint64_t value) :
m_value(value),
m_owner(nullptr)
{
    if (s_throw.load())
    {
        throw 19;
    }
    s_live.fetch_add(1);
}

LockFreeHashMapPoolTestValue::~LockFreeHashMapPoolTestValue()
{
    if (s_pause.load() >= 0 && static_cast<uint64_t>(s_pause.load()) == m_value)
    {
        s_entered.store(true);
        while (!s_resume.load())
        {
            std::this_thread::yield();
        }
    }
    s_live.fetch_sub(1);
    if (m_owner != nullptr)
    {
        m_owner->store(false);
    }
}

void LockFreeHashMapPoolTests::check(bool condition, const char* name)
{
    ++s_checks;
    if (!condition)
    {
        ++s_failed;
        std::cerr << "POOL_FAILURE " << name << std::endl;
        throw LockFreeHashMapTestCheckFailed;
    }
}

void LockFreeHashMapPoolTests::warmRuntime()
{
    int64_t previous = LockFreeHashMapPoolTestAllocation::s_live.load();
    size_t stable = 0;
    for (size_t round = 0; round < 32; ++round)
    {
        // 单独触发运行库异常设施，不触及任何被测池对象
        try
        {
            throw std::bad_alloc();
        }
        catch (const std::bad_alloc&)
        {

        }
#ifndef LOCKFREEHASHMAP_TEST_SINGLE_THREAD
        {
#if defined(_MSC_VER) && _MSC_VER < 1900
            // v120 运行库按同时活动的工作线程建立调度上下文，不能让先创建的线程提前离场。
            std::atomic<size_t> ready(0);
            std::atomic<bool> missed(false);
#endif
            std::vector<LockFreeHashMapTestThread> workers;
            workers.reserve(8);
            for (size_t i = 0; i < 8; ++i)
            {
                // 仅使用线程设施，模拟争用用例的同时在线人数和让出执行机会的操作。
                workers.push_back(LockFreeHashMapTestThread([&]()
                {
                    std::hash<std::thread::id>()(std::this_thread::get_id());
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
#if defined(_MSC_VER) && _MSC_VER < 1900
                    std::this_thread::yield();
                    if (!LockFreeHashMapTestThread::meetEight(ready))
                    {
                        missed.store(true);
                    }
#endif
                }));
            }
            for (size_t i = 0; i < workers.size(); ++i)
            {
                workers[i].join();
            }
#if defined(_MSC_VER) && _MSC_VER < 1900
            check(!missed.load() && ready.load() == 8, "runtime control covers eight simultaneous workers");
#endif
        }
#endif
        int64_t current = LockFreeHashMapPoolTestAllocation::s_live.load();
        std::cout << "POOL_RUNTIME_CONTROL round=" << round << " live=" << current << std::endl;
        stable = current == previous ? stable + 1 : 0;
        previous = current;
        if (stable == 8)
        {
            return;
        }
    }
    check(false, "runtime-only allocation control stabilizes");
}

void LockFreeHashMapPoolTests::boundaries()
{
    typedef LockFreeHashMapPoolTestValue Value;
    typedef LockFreeHashMapPoolSlot<Value> Slot;
    {
        // 目录和硬上限允许增长，但光是必需槽位的字节数就超出了地址空间。预检不分配内存。
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 0;
        config.maximumCapacity = -1;
        const size_t maximum = (std::numeric_limits<size_t>::max)();
        config.directoryCapacity = maximum / sizeof(LockFreeHashMapPoolEntry);
        check(LockFreeHashMapPool<Value>::validConfig(config, 65), "required slots fit after growth");
        check(!LockFreeHashMapPool<Value>::validConfig(config, maximum / sizeof(Slot) + 1),
            "required slot bytes exceed address space");
    }
    {
        // 用真实的第二次申请触发内部reclaim和增长，核对辅助保护不会污染外层提示。
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 1;
        config.maximumCapacity = 2;
        config.protectionRecordCount = 2;
        LockFreeHashMapPool<Value> pool;
        check(pool.initialize(config) == LockFreeHashMapOk, "nested reclaim hint fixture initialized");
        LockFreeHashMapEpoch::remember(0);
        {
            LockFreeHashMapEpochGuard guard(pool.epoch());
            check(guard.record() != nullptr, "nested reclaim hint fixture protected");
            LockFreeHashMapStatus status;
            typedef LockFreeHashMapPoolReturn<Value> Return;
            std::unique_ptr<Slot, Return> first(pool.acquire(*guard.record(), status), Return(&pool));
            check(first.get() != nullptr && status == LockFreeHashMapOk, "first reserved slot fills initial capacity");
            std::unique_ptr<Slot, Return> second(pool.acquire(*guard.record(), status), Return(&pool));
            check(second.get() != nullptr && status == LockFreeHashMapOk && second.get() != first.get() &&
                LockFreeHashMapEpoch::hint() == 0 && guard.record() == pool.epoch()->record(0),
                "real nested reclaim and growth retain the outer record hint");
        }
        LockFreeHashMapPoolStats stats = pool.stats();
        check(stats.capacity == 2 && stats.reusableFree == 2 && stats.occupied == 0,
            "hint fixture returns both unconstructed slots without retaining resources");
    }
    const size_t capacities[] = { 1, 2, 63, 64, 65, 127, 128, 129, 65535, 65536 };
    for (size_t test = 0; test < sizeof(capacities) / sizeof(capacities[0]); ++test)
    {
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = capacities[test];
        config.maximumCapacity = static_cast<int64_t>(config.initialCapacity);
        LockFreeHashMapPool<Value> pool;
        check(pool.initialize(config) == LockFreeHashMapOk, "boundary initialization");
        std::vector<Slot*> slots;
        slots.reserve(config.initialCapacity);
        {
            LockFreeHashMapEpochGuard guard(pool.epoch());
            check(guard.record() != nullptr, "池测试操作已取得保护记录");
            LockFreeHashMapStatus status;
            for (size_t i = 0; i < config.initialCapacity; ++i)
            {
                Slot* slot = pool.acquire(*guard.record(), status);
                if (slot == nullptr || status != LockFreeHashMapOk)
                {
                    check(false, "every configured slot is usable");
                    break;
                }
                // 通用池允许用空槽地址定位构造。发布后两种取址方式必须指向同一个存活对象。
                void* storage = static_cast<void*>(slot->payload());
                check(storage == static_cast<void*>(&slot->m_payload), "raw slot address before construction");
                Value* live = ::new (storage) Value(i);
                slot->m_kind.store(1);
                check(live == slot->payload() && live == slot->livePayload(), "constructed slot preserves object identity");
                slots.push_back(slot);
            }
            check(pool.acquire(*guard.record(), status) == nullptr && status == LockFreeHashMapCapacityLimit, "full pool refuses without extra allocation");
            for (size_t i = 0; i < slots.size(); ++i)
            {
                check(slots[i]->payload()->m_value == i, "simultaneous slots are distinct");
                pool.retire(slots[i]);
            }
            check(pool.reclaim() == 0 && Value::s_live.load() == static_cast<int64_t>(slots.size()), "own reader prevents premature reuse");
        }
        check(pool.reclaim() == slots.size() && Value::s_live.load() == 0, "all retired payloads reclaimed after exit");
        LockFreeHashMapPoolStats stats = pool.stats();
        check(stats.capacity == config.initialCapacity && stats.reusableFree == stats.capacity && stats.occupied == 0 &&
            stats.retired == 0 && stats.peakBudget == config.initialCapacity, "exact quiescent bitmap accounting");
        if (config.initialCapacity == 1)
        {
            // 不释放批次，必须在原地址开始第二个对象的生命周期。
            {
                LockFreeHashMapEpochGuard guard(pool.epoch());
                check(guard.record() != nullptr, "reuse guard acquired");
                LockFreeHashMapStatus status;
                Slot* slot = pool.acquire(*guard.record(), status);
                check(slot != nullptr && status == LockFreeHashMapOk && slot == slots[0] &&
                    slot->m_kind.load() == 0 && slot->m_retired.load() == 0, "same slot cleared before reuse");
                void* storage = static_cast<void*>(slot->payload());
                check(storage == static_cast<void*>(&slot->m_payload), "reused slot is raw storage");
                Value* live = ::new (storage) Value(902);
                slot->m_kind.store(1);
                check(slot->livePayload() == live && slot->payload() == live && live->m_value == 902 &&
                    Value::s_live.load() == 1, "reconstructed object is the only live payload");
                pool.retire(slot);
            }
            check(pool.reclaim() == 1 && Value::s_live.load() == 0, "reconstructed payload reclaimed exactly once");
        }
        pool.freeBlocks();
        check(pool.stats().budget == 0 && pool.stats().blockCount == 0, "explicit release bypasses automatic floor");
        {
            LockFreeHashMapEpochGuard guard(pool.epoch());
            check(guard.record() != nullptr, "池测试操作已取得保护记录");
            LockFreeHashMapStatus status;
            Slot* slot = pool.acquire(*guard.record(), status);
            check(slot != nullptr && status == LockFreeHashMapOk, "pool reusable after explicit release");
            pool.release(slot);
        }
    }
    {
        // 外部静止时注入不可自然到达的块借用计数边界；位图空闲不等于借用预算可用。
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 1;
        config.maximumCapacity = 1;
        LockFreeHashMapPool<Value> pool;
        LockFreeHashMapStatus initialized = pool.initialize(config);
        check(initialized == LockFreeHashMapOk, "lease exhaustion fixture initialization");
        if (initialized != LockFreeHashMapOk)
        {
            return;
        }
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "lease exhaustion fixture protection");
        if (guard.record() == nullptr)
        {
            return;
        }
        LockFreeHashMapStatus status;
        Slot* slot = pool.acquire(*guard.record(), status);
        check(slot != nullptr, "lease exhaustion fixture slot");
        if (slot == nullptr)
        {
            return;
        }
        LockFreeHashMapPoolBlock<Value>* block = slot->m_block;
        pool.release(slot);
        uint64_t saved = block->m_leases.load();
        const uint64_t exhausted[] = { UINT64_C(0xfffffffc), UINT64_C(0xffffffff) };
        for (size_t i = 0; i < sizeof(exhausted) / sizeof(exhausted[0]); ++i)
        {
            block->m_leases.store(saved | exhausted[i]);
            Slot* rejected = nullptr;
            try
            {
                rejected = pool.acquire(*guard.record(), status);
            }
            catch (...)
            {
                block->m_leases.store(saved);
                throw;
            }
            block->m_leases.store(saved);
            check(rejected == nullptr && status == LockFreeHashMapCapacityLimit, "lease budget exhaustion at hard capacity reports capacity limit without spinning");
            if (rejected != nullptr)
            {
                // 错误路径由外层池析构收拢空槽，不继续使用已被错误改动的位图。
                return;
            }
        }
        slot = pool.acquire(*guard.record(), status);
        check(slot != nullptr && status == LockFreeHashMapOk, "restored lease budget permits immediate reuse");
        pool.release(slot);
    }
    for (size_t spare = 0; spare < 2; ++spare)
    {
        // 同时持有两份操作保护，确定第一份缓存仍在使用；有余量时第二份必须能独立扩容。
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 4;
        config.maximumCapacity = spare == 0 ? 4 : 8;
        // context 是增长时的观测；固定申请四槽，便于核对预留上限及另一个公共块。
        config.growPolicy = [](const LockFreeHashMapGrowContext& context)
        {
            (void)context;
            return size_t(4);
        };
        LockFreeHashMapPool<Value> pool;
        check(pool.initialize(config) == LockFreeHashMapOk, "active cache fixture initialization");
        {
            LockFreeHashMapEpochGuard competitor(pool.epoch());
            LockFreeHashMapEpochRecord* source = nullptr;
            LockFreeHashMapStatus status;
            Slot* first = nullptr;
            {
                LockFreeHashMapEpochGuard owner(pool.epoch());
                if (owner.record() == nullptr || competitor.record() == nullptr)
                {
                    check(false, "active cache fixture protection");
                    return;
                }
                source = owner.record();
                first = pool.acquire(*owner.record(), status);
                if (first == nullptr || status != LockFreeHashMapOk)
                {
                    check(false, "active cache fixture first slot");
                    return;
                }
                check(owner.record()->m_cachedCount.load() == 3, "active owner retains three cached free slots");
                Slot* second = pool.acquire(*competitor.record(), status);
                if (spare == 0)
                {
                    check(second == nullptr && status == LockFreeHashMapCapacityLimit,
                        "active cached free slots at hard capacity report capacity limit");
                }
                else
                {
                    check(second != nullptr && status == LockFreeHashMapOk && second->m_block != first->m_block,
                        "active cached free slots do not prevent independent growth below capacity");
                }
                check(owner.record()->m_cachedCount.load() == 3, "competing allocation does not steal an active cache");
                pool.release(second);
            }
            // 上限四槽，仍占着首槽且无公开空位。只有转移原记录缓存才能成功。
            if (spare == 0)
            {
                check(competitor.record() != source && source->m_cachedCount.load() == 3 &&
                    competitor.record()->m_cachedCount.load() == 0, "only inactive source holds free slots");
                const uintptr_t expected = source->m_cachedSlots[2];
                Slot* transferred = pool.acquire(*competitor.record(), status);
                check(transferred != nullptr && status == LockFreeHashMapOk && transferred != first &&
                    reinterpret_cast<uintptr_t>(transferred) == expected && source->m_cachedCount.load() == 2,
                    "active competitor takes one slot only from the inactive cache");
                pool.release(transferred);
            }
            pool.release(first);
        }
        {
            // 原持有者退出后，缓存可以再次借用，不把一次容量不足变成永久拒绝。
            LockFreeHashMapEpochGuard guard(pool.epoch());
            if (guard.record() == nullptr)
            {
                check(false, "active cache recovery protection");
                return;
            }
            LockFreeHashMapStatus status;
            Slot* recovered = pool.acquire(*guard.record(), status);
            check(recovered != nullptr && status == LockFreeHashMapOk, "cached capacity becomes reusable after owner exits");
            pool.release(recovered);
        }
        LockFreeHashMapPoolStats stats = pool.stats();
        check(stats.budget == static_cast<size_t>(config.maximumCapacity) && stats.occupied == 0 && stats.retired == 0,
            "capacity status fixtures return all occupied slots without exceeding budget");
        pool.freeBlocks();
        check(pool.stats().budget == 0, "capacity status fixture releases all blocks");
    }
    {
        // 对齐存储不够时应在形成错位指针前拒绝。支持时检查整个数组的步长和字段偏移。
        typedef LockFreeHashMapPoolAlignedValue Aligned;
        typedef LockFreeHashMapPool<Aligned> AlignedPool;
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 3;
        AlignedPool pool;
        LockFreeHashMapPoolBlock<Aligned> block;
        const LockFreeHashMapStatus state = pool.initialize(config);
        const bool built = block.initialize(3);
        const bool supported = std::alignment_of<typename std::aligned_storage<sizeof(Aligned), 16>::type>::value >= 16;
        check(AlignedPool::validConfig(config) == supported && built == supported &&
            state == (supported ? LockFreeHashMapOk : LockFreeHashMapUnsupported),
            "direct pool and block agree on extended alignment");
        if (built)
        {
            for (size_t i = 0; i < 3; ++i)
            {
                check(reinterpret_cast<uintptr_t>(&block.m_slots[i].m_payload) % 16 == 0,
                    "all slots honor requested payload alignment");
            }
        }
    }
    LockFreeHashMapPoolConfig invalid;
    invalid.maximumCapacity = -2;
    LockFreeHashMapPool<Value> bad;
    check(bad.initialize(invalid) == LockFreeHashMapInvalidArgument, "negative configuration rejected");
    invalid.maximumCapacity = 1;
    check(bad.initialize(invalid) == LockFreeHashMapInvalidArgument, "initial exceeds maximum rejected");
    {
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 4096;
        config.maximumCapacity = 4096;
        LockFreeHashMapPool<Value> pool;
        check(pool.initialize(config) == LockFreeHashMapOk, "bounded reclaim pool initialization");
        {
            LockFreeHashMapEpochGuard guard(pool.epoch());
            check(guard.record() != nullptr, "池测试操作已取得保护记录");
            LockFreeHashMapStatus status;
            for (size_t i = 0; i < 4096; ++i)
            {
                Slot* slot = pool.acquire(*guard.record(), status);
                if (slot == nullptr)
                {
                    check(false, "bounded reclaim initial slots");
                    break;
                }
                ::new (static_cast<void*>(&slot->m_payload)) Value(i);
                slot->m_kind.store(1);
                pool.retire(slot);
            }
        }
        size_t reclaimed = 0;
        for (size_t i = 0; i < 64; ++i)
        {
            const size_t batch = pool.reclaim(1);
            reclaimed += batch;
            check(batch == 64 && Value::s_live.load() == static_cast<int64_t>(4096 - (i + 1) * 64),
                "each one-word budget destroys exactly one full word");
        }
        check(reclaimed == 4096 && pool.stats().occupied == 0, "bounded maintenance eventually visits every word of a large block");
    }
}

void LockFreeHashMapPoolTests::exceptions()
{
    typedef LockFreeHashMapPoolTestValue Value;
    // 初始化五个申请点：保护记录、目录、块对象、槽数组、位图数组
    for (int64_t fail = 0; fail < 5; ++fail)
    {
        int64_t before = LockFreeHashMapPoolTestAllocation::s_live.load();
        {
            LockFreeHashMapPool<Value> pool;
            LockFreeHashMapPoolConfig config;
            LockFreeHashMapPoolTestAllocation::s_fail.store(fail);
            LockFreeHashMapStatus status = pool.initialize(config);
            LockFreeHashMapPoolTestAllocation::s_fail.store(-1);
            check(status == LockFreeHashMapNoMemory, "each initialization allocation failure is reported");
        }
        check(LockFreeHashMapPoolTestAllocation::s_live.load() == before, "failed initialization has zero allocation delta");
    }
    for (int64_t fail = 0; fail < 3; ++fail)
    {
        LockFreeHashMapPool<Value> pool;
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 0;
        check(pool.initialize(config) == LockFreeHashMapOk, "empty pool initialization");
        int64_t before = LockFreeHashMapPoolTestAllocation::s_live.load();
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "池测试操作已取得保护记录");
        LockFreeHashMapStatus status;
        const uint64_t initialAttempts = pool.stats().systemAllocationCount;
        LockFreeHashMapPoolTestAllocation::s_fail.store(fail);
        LockFreeHashMapPoolSlot<Value>* slot = pool.acquire(*guard.record(), status);
        LockFreeHashMapPoolTestAllocation::s_fail.store(-1);
        check(slot == nullptr && status == LockFreeHashMapNoMemory && pool.stats().budget == 0 &&
            pool.stats().systemAllocationCount == initialAttempts + static_cast<uint64_t>(fail) + 1, "growth failure returns every reservation");
        check(LockFreeHashMapPoolTestAllocation::s_live.load() == before, "failed growth has zero allocation delta");
        slot = pool.acquire(*guard.record(), status);
        check(slot != nullptr && status == LockFreeHashMapOk &&
            pool.stats().systemAllocationCount == initialAttempts + static_cast<uint64_t>(fail) + 4,
            "growth retry adds three allocation attempts after the failed prefix");
        // 失败的增长不应推进扫描上界，成功重试仍然使用目录首项。
        check(guard.record()->m_blockHint == 0, "failed allocation leaves the first directory entry reusable");
        if (slot != nullptr)
        {
            Value::s_throw.store(true);
            bool caught = false;
            try
            {
                ::new (static_cast<void*>(&slot->m_payload)) Value(7);
                slot->m_kind.store(1);
            }
            catch (...)
            {
                caught = true;
            }
            Value::s_throw.store(false);
            pool.release(slot);
            check(caught && Value::s_live.load() == 0 && pool.stats().occupied == 0, "construction failure returns raw slot once");
        }
    }
}

void LockFreeHashMapPoolTests::policies()
{
    typedef LockFreeHashMapPoolTestValue Value;
    for (size_t threshold = 0; threshold <= 1; ++threshold)
    {
        size_t calls = 0;
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 1;
        config.maximumCapacity = 2;
        config.growFreeThreshold = threshold;
        // 只在当前串行夹具中调用，核对共同契约的容量上下文
        config.growPolicy = [&](const LockFreeHashMapGrowContext& context) -> size_t
        {
            ++calls;
            check(context.initialCapacity == 1 && context.currentCapacity == 1 && context.successfulGrowCount == 0, "growth context before first publication");
            return 100;
        };
        LockFreeHashMapPool<Value> pool;
        check(pool.initialize(config) == LockFreeHashMapOk, "policy pool initialization");
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "池测试操作已取得保护记录");
        LockFreeHashMapStatus status;
        LockFreeHashMapPoolSlot<Value>* first = pool.acquire(*guard.record(), status);
        check(first != nullptr && calls == threshold && pool.stats().budget == 1 + threshold, "zero and positive threshold trigger differ");
        // 第二次申请时正阈值会再次评估；改用默认固定上下文检查之外的独立夹具
        if (threshold == 0)
        {
            LockFreeHashMapPoolSlot<Value>* second = pool.acquire(*guard.record(), status);
            check(second != nullptr && calls == 1 && pool.stats().capacity == 2 && pool.stats().successfulGrowCount == 1, "growth is clipped to hard maximum");
            pool.release(second);
        }
        pool.release(first);
    }
    for (int mode = 0; mode < 2; ++mode)
    {
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 0;
        // 模式零拒绝增长，模式一抛可捕获异常，均不得偷偷改用默认增长
        config.growPolicy = [mode](const LockFreeHashMapGrowContext& context) -> size_t
        {
            (void)context;
            if (mode != 0)
            {
                throw 23;
            }
            return 0;
        };
        LockFreeHashMapPool<Value> pool;
        check(pool.initialize(config) == LockFreeHashMapOk, "refusing policy initialization");
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "池测试操作已取得保护记录");
        LockFreeHashMapStatus status;
        check(pool.acquire(*guard.record(), status) == nullptr && status == (mode == 0 ? LockFreeHashMapGrowthDeclined : LockFreeHashMapUserException) &&
            pool.stats().budget == 0, "policy refusal and exception remain distinct");
    }
}

void LockFreeHashMapPoolTests::growthDuringRelease()
{
    typedef LockFreeHashMapPoolTestValue Value;
    typedef LockFreeHashMapPoolSlot<Value> Slot;
    for (int mode = 0; mode < 2; ++mode)
    {
        std::atomic<bool> entered(false), resume(false);
        LockFreeHashMapPoolConfig config;
        config.setInitialCapacity(1);
        config.setMaximumCapacity(1);
        config.setProtectionRecordCount(2);
        config.setGrowPolicy([&](const LockFreeHashMapGrowContext& context) -> size_t
        {
            (void)context;
            entered.store(true);
            while (!resume.load())
            {
                std::this_thread::yield();
            }
            if (mode != 0)
            {
                throw 31;
            }
            return 0;
        });
        LockFreeHashMapPool<Value> pool;
        check(pool.initialize(config) == LockFreeHashMapOk, "prepare one-slot concurrent release");
        {
            LockFreeHashMapEpochGuard owner(pool.epoch());
            check(owner.record() != nullptr, "owner admitted");
            LockFreeHashMapStatus status = LockFreeHashMapInvalidArgument;
            Slot* candidate = pool.acquire(*owner.record(), status);
            check(candidate != nullptr && status == LockFreeHashMapOk, "reserve only slot");
            LockFreeHashMapStatus observed = LockFreeHashMapInvalidArgument;
            bool acquired = false;
            LockFreeHashMapTestThread requester([&]()
            {
                LockFreeHashMapEpochGuard guard(pool.epoch());
                if (guard.record() != nullptr)
                {
                    Slot* slot = pool.acquire(*guard.record(), observed);
                    acquired = slot != nullptr;
                    pool.release(slot);
                }
            });
            try
            {
                waitForPause(entered);
                pool.release(candidate);
                resume.store(true);
                requester.join();
            }
            catch (...)
            {
                resume.store(true);
                if (requester.joinable())
                {
                    requester.join();
                }
                throw;
            }
            check(mode == 0 ? acquired && observed == LockFreeHashMapOk :
                !acquired && observed == LockFreeHashMapUserException, "concurrent release must not hide a policy exception");
        }
        check(pool.occupied() == 0 && pool.budget() == 1, "failed demand growth keeps one reusable slot");
    }
}

void LockFreeHashMapPoolTests::waitForPause(const std::atomic<bool>& entered)
{
    const uint64_t start = releaseTime();
    check(start != 0, "monotonic clock available for paused worker");
    while (!entered.load() && releaseTime() - start < 10000)
    {
        std::this_thread::yield();
    }
    check(entered.load(), "worker entered the expected pause before timeout");
}

void LockFreeHashMapPoolTests::paused()
{
    typedef LockFreeHashMapPoolTestValue Value;
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 1;
    config.maximumCapacity = 1;
    LockFreeHashMapPool<Value> pool;
    check(pool.initialize(config) == LockFreeHashMapOk, "paused pool initialization");
    std::atomic<bool> ready(false), resume(false), correct(false);
    LockFreeHashMapPoolSlot<Value>* slot = nullptr;
    {
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "池测试操作已取得保护记录");
        LockFreeHashMapStatus status;
        slot = pool.acquire(*guard.record(), status);
        if (slot == nullptr)
        {
            check(false, "paused initial allocation");
            return;
        }
        ::new (static_cast<void*>(&slot->m_payload)) Value(73);
        slot->m_kind.store(1);
    }
    // 子线程先持保护再读槽；主线程只在 ready 后移除来源并退役
    LockFreeHashMapTestThread reader([&]()
    {
        LockFreeHashMapEpochGuard guard(pool.epoch());
        ready.store(true);
        while (!resume.load())
        {
            std::this_thread::yield();
        }
        correct.store(guard.record() != nullptr && Value::s_live.load() == 1 && slot->payload()->m_value == 73);
    });
    try
    {
        waitForPause(ready);
        {
            LockFreeHashMapEpochGuard guard(pool.epoch());
            check(guard.record() != nullptr, "暂停读者期间主线程仍取得独立保护记录");
            pool.retire(slot);
        }
        // 撤销退役者自己的保护，让暂停读者成为唯一能阻止旧槽回收的线程。
        check(pool.reclaim() == 0 && Value::s_live.load() == 1, "paused reader pins old payload");
        {
            LockFreeHashMapEpochGuard guard(pool.epoch());
            check(guard.record() != nullptr, "新代申请者取得独立保护记录");
            LockFreeHashMapStatus status;
            check(pool.acquire(*guard.record(), status) == nullptr && status == LockFreeHashMapCapacityLimit, "bounded pool refuses while paused reader remains");
        }
        resume.store(true);
        reader.join();
    }
    catch (...)
    {
        resume.store(true);
        reader.join();
        throw;
    }
    check(correct.load() && pool.reclaim() == 1 && Value::s_live.load() == 0, "reader exits before payload destruction");
}

void LockFreeHashMapPoolTests::contention()
{
    typedef LockFreeHashMapPoolTestValue Value;
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 0;
    config.maximumCapacity = 129;
    config.protectionRecordCount = 32;
    std::atomic<size_t> ready(0);
    LockFreeHashMapPoolTestOwner owners[129];
    LockFreeHashMapPool<Value> pool;
    check(pool.initialize(config) == LockFreeHashMapOk, "concurrent pool initialization");
    LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<uint64_t> completed(0), refused(0), errors(0);
    std::vector<LockFreeHashMapTestThread> workers;
    workers.reserve(8);
    for (size_t thread = 0; thread < 8; ++thread)
    {
        // 每次申请保留独立值直至退役；回收与其他线程的申请、退役交叠
        workers.push_back(LockFreeHashMapTestThread([&, thread]()
        {
            bool first = true;
            for (size_t round = 0; round < 20000; ++round)
            {
                {
                    LockFreeHashMapEpochGuard guard(pool.epoch());
                    if (guard.record() == nullptr)
                    {
                        errors.fetch_add(1);
                        continue;
                    }
                    LockFreeHashMapStatus status;
                    LockFreeHashMapPoolSlot<Value>* slot = pool.acquire(*guard.record(), status);
                    if (slot == nullptr)
                    {
                        refused.fetch_add(1);
                        if (status != LockFreeHashMapCapacityLimit)
                        {
                            errors.fetch_add(1);
                        }
                    }
                    else
                    {
                        // 地址表不删除元素。相同地址从同一位置探测，冲突写入前只允许一个拥有者。
                        const uintptr_t address = reinterpret_cast<uintptr_t>(slot);
                        size_t index = (address >> 4) % 129;
                        std::atomic<bool>* owner = nullptr;
                        for (size_t probe = 0; probe < 129; ++probe)
                        {
                            uintptr_t empty = 0;
                            if (owners[index].m_address.compare_exchange_strong(empty, address) || empty == address)
                            {
                                owner = &owners[index].m_active;
                                break;
                            }
                            index = (index + 1) % 129;
                        }
                        if (owner == nullptr || owner->exchange(true) || status != LockFreeHashMapOk ||
                            slot->m_kind.load() != 0 || slot->m_retired.load() != 0)
                        {
                            errors.fetch_add(1);
                            return;
                        }
                        if (first)
                    {
                        first = false;
                        if (!LockFreeHashMapTestThread::meetEight(ready))
                        {
                            errors.fetch_add(1);
                        }
                    }
                    uint64_t marker = (uint64_t(thread) << 32) | round;
                        Value* value = ::new (static_cast<void*>(&slot->m_payload)) Value(marker);
                        value->m_owner = owner;
                        slot->m_kind.store(2);
                        if (slot->payload()->m_value != marker)
                        {
                            errors.fetch_add(1);
                        }
                        pool.retire(slot);
                        completed.fetch_add(1);
                    }
                }
                if ((round & 31) == 0)
                {
                    pool.reclaim();
                }
            }
        }));
    }
    for (size_t i = 0; i < workers.size(); ++i)
    {
        workers[i].join();
    }
    pool.reclaim();
    LockFreeHashMapPoolStats stats = pool.stats();
    for (size_t i = 0; i < 129; ++i)
    {
        check(!owners[i].m_active.load(), "each independent slot owner released after destruction");
    }
    check(errors.load() == 0 && ready.load() == 8 && completed.load() + refused.load() == 160000, "160000 attempts preserve exclusive slot ownership");
    check(stats.budget <= 129 && stats.peakBudget <= 129 && stats.reservedCapacity == 0 && stats.occupied == 0 &&
        stats.retired == 0 && Value::s_live.load() == 0, "concurrent growth never exceeds hard budget and all values reclaimed");
}

uint64_t LockFreeHashMapPoolTests::releaseTime()
{
#if defined(_WIN32) && defined(_MSC_VER) && _MSC_VER < 1900
    LARGE_INTEGER ticks = {}, frequency = {};
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0 ||
        !QueryPerformanceCounter(&ticks) || ticks.QuadPart < 0)
    {
        return 0;
    }
    const uint64_t seconds = static_cast<uint64_t>(ticks.QuadPart / frequency.QuadPart);
    const uint64_t remainder = static_cast<uint64_t>(ticks.QuadPart % frequency.QuadPart);
    return seconds * 1000 + static_cast<uint64_t>(double(remainder) * 1000 / double(frequency.QuadPart)) + 1;
#else
    const int64_t tick = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return tick > 0 ? static_cast<uint64_t>(tick) : 0;
#endif
}

void LockFreeHashMapPoolTests::waitForIdle()
{
    const uint64_t start = releaseTime();
    check(start != 0, "monotonic time available for idle observation");
    for (size_t i = 0; i < 64; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        const uint64_t current = releaseTime();
        if (current >= start && current - start >= 4)
        {
            return;
        }
    }
    check(false, "idle time did not advance");
}

void LockFreeHashMapPoolTests::idleAfterPolicy()
{
    typedef LockFreeHashMapPoolTestValue Value;
    uint64_t beforeRelease = 0;
    bool reused = false;
    LockFreeHashMapPool<Value> pool;
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 0;
    config.maximumCapacity = 1;
    // 在策略返回前让另一线程借用整块并跨越毫秒边界，直接记录归还前的同源时间下界。
    config.shrinkPolicy = [&](const LockFreeHashMapShrinkContext&) -> LockFreeHashMapShrinkDecision
    {
        LockFreeHashMapTestThread owner([&]()
        {
            LockFreeHashMapEpochGuard guard(pool.epoch());
            LockFreeHashMapStatus status;
            if (guard.record() != nullptr)
            {
                LockFreeHashMapPoolSlot<Value>* slot = pool.acquire(*guard.record(), status);
                reused = status == LockFreeHashMapOk && slot != nullptr;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                beforeRelease = releaseTime();
                pool.release(slot);
            }
        });
        owner.join();
        return LockFreeHashMapShrinkDecision(1, 1000);
    };
    check(pool.initialize(config) == LockFreeHashMapOk, "one-slot shrink initialization");
    LockFreeHashMapEpochGuard guard(pool.epoch());
    check(guard.record() != nullptr, "hold the block across the idle observation");
    LockFreeHashMapStatus status;
    LockFreeHashMapPoolSlot<Value>* slot = pool.acquire(*guard.record(), status);
    check(status == LockFreeHashMapOk && slot != nullptr, "allocate the only shrink candidate");
    LockFreeHashMapPoolBlock<Value>* block = slot->m_block;
    pool.release(slot);
    check(pool.shrink().m_status == LockFreeHashMapOk && reused && beforeRelease > 0 &&
        block->m_idle >= beforeRelease &&
        block->m_idleLease == block->m_leases.load(), "idle time starts after the last borrow during policy evaluation");
}

void LockFreeHashMapPoolTests::policyBoundaries()
{
    typedef LockFreeHashMapPoolTestValue Value;
    size_t grows = 0;
    size_t observations = 0;
    LockFreeHashMapShrinkContext observed = {};
    LockFreeHashMapShrinkDecision request;
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 3;
    config.maximumCapacity = 5;
    config.growFreeThreshold = 1;
    // 只允许一次增长，阈值上方还有两槽时不应调用。
    config.growPolicy = [&](const LockFreeHashMapGrowContext&) -> size_t
    {
        ++grows;
        return 2;
    };
    config.shrinkPolicy = [&](const LockFreeHashMapShrinkContext& context) -> LockFreeHashMapShrinkDecision
    {
        ++observations;
        observed = context;
        return request;
    };
    LockFreeHashMapPool<Value> pool;
    check(pool.initialize(config) == LockFreeHashMapOk, "initialize policy boundary pool");
    check(pool.shrink().m_status == LockFreeHashMapOk && observations == 1 &&
        observed.initialCapacity == 3 && observed.currentCapacity == 3 && observed.reusableFreeCapacity == 3 &&
        !observed.hasSuccessfulGrow && observed.successfulGrowCount == 0 && observed.millisecondsSinceLastGrow == 0,
        "no growth history before the first extra block");
    uint64_t beforeGrowth = 0;
    uint64_t afterGrowth = 0;
    {
        LockFreeHashMapEpochGuard owner(pool.epoch());
        check(owner.record() != nullptr, "acquire owner for threshold boundary");
        LockFreeHashMapStatus status;
        LockFreeHashMapPoolSlot<Value>* first = pool.acquire(*owner.record(), status);
        check(first != nullptr && status == LockFreeHashMapOk && grows == 0 && pool.stats().reusableFree == 2,
            "two free slots remain above threshold one");
        beforeGrowth = releaseTime();
        LockFreeHashMapPoolSlot<Value>* second = pool.acquire(*owner.record(), status);
        afterGrowth = releaseTime();
        check(second != nullptr && status == LockFreeHashMapOk && grows == 1 && pool.stats().capacity == 5,
            "one free slot triggers growth at equality");
        check(pool.shrink().m_status == LockFreeHashMapOk && observations == 2 && observed.currentCapacity == 5 &&
            observed.reusableFreeCapacity == 3 && observed.hasSuccessfulGrow && observed.successfulGrowCount == 1,
            "held and cached slots differ in the shrink context");
        pool.release(second);
        pool.release(first);
    }
    // 让两槽块跨过空闲阈值，再分别禁止新关闭和只给一个槽的缩容预算。
    request = LockFreeHashMapShrinkDecision(2, 1);
    check(pool.shrink().m_status == LockFreeHashMapOk && observations == 3 && observed.reusableFreeCapacity == 5,
        "start idle time with both slots returned");
    waitForIdle();
    request = LockFreeHashMapShrinkDecision(2, 0);
    const uint64_t beforePolicy = releaseTime();
    const LockFreeHashMapResult disabled = pool.shrink();
    const uint64_t afterPolicy = releaseTime();
    check(disabled.m_status == LockFreeHashMapOk && disabled.m_count == 0 && observations == 4 &&
        pool.stats().closedCapacity == 0 && beforeGrowth > 0 && beforeGrowth <= afterGrowth && afterGrowth < beforePolicy &&
        observed.millisecondsSinceLastGrow >= beforePolicy - afterGrowth &&
        observed.millisecondsSinceLastGrow <= afterPolicy - beforeGrowth, "disabled shrink still reports actual elapsed time");
    request = LockFreeHashMapShrinkDecision(1, 1);
    check(pool.shrink().m_status == LockFreeHashMapOk && observations == 5 &&
        pool.stats().capacity == 5 && pool.stats().closedCapacity == 0, "one slot cannot close a two-slot block");
    request = LockFreeHashMapShrinkDecision(2, 1);
    check(pool.shrink().m_status == LockFreeHashMapOk && observations == 6 && pool.stats().closedCapacity == 2,
        "sufficient budget closes the eligible block");
    request = LockFreeHashMapShrinkDecision();
    const LockFreeHashMapResult finished = pool.shrink();
    check(finished.m_status == LockFreeHashMapOk && finished.m_count == 2 && observations == 7 &&
        observed.currentCapacity == 5 && observed.reusableFreeCapacity == 3 && pool.stats().capacity == 3,
        "closed capacity is retained but not reusable until final release");
}

void LockFreeHashMapPoolTests::finishClosing()
{
    typedef LockFreeHashMapPoolTestValue Value;
    for (size_t mode = 0; mode < 4; ++mode)
    {
        LockFreeHashMapPoolConfig config;
        config.initialCapacity = 0;
        config.maximumCapacity = 1;
        // 首次确认空闲，下一次只关闭块，此时尚未满足释放代际。
        config.shrinkPolicy = [](const LockFreeHashMapShrinkContext&) -> LockFreeHashMapShrinkDecision
        {
            return LockFreeHashMapShrinkDecision(1, 1);
        };
        LockFreeHashMapPool<Value> pool;
        check(pool.initialize(config) == LockFreeHashMapOk, "closing pool initialization");
        {
            LockFreeHashMapEpochGuard owner(pool.epoch());
            check(owner.record() != nullptr, "create one idle block");
            LockFreeHashMapStatus status;
            LockFreeHashMapPoolSlot<Value>* slot = pool.acquire(*owner.record(), status);
            check(status == LockFreeHashMapOk && slot != nullptr, "borrow one slot before closing");
            if (mode >= 2)
            {
                // 只有本线程持有这个块。模拟活动序号已满且旧空闲标记看似可用。
                slot->m_block->m_leases.fetch_or(UINT64_C(0x7fffffff00000000));
                slot->m_block->m_idleLease = 0;
                slot->m_block->m_idle = 1;
            }
            pool.release(slot);
        }
        check(pool.shrink().m_status == LockFreeHashMapOk && pool.stats().closedCapacity == 0,
            "first idle observation never closes a block, including saturated activity");
        waitForIdle();
        if (mode == 2)
        {
            // 饱和重置后再次借还，不能把这次活动之前的空闲时间用于关闭。
            {
                LockFreeHashMapEpochGuard next(pool.epoch());
                check(next.record() != nullptr, "admit a post-saturation borrower");
                LockFreeHashMapStatus status;
                LockFreeHashMapPoolSlot<Value>* reused = pool.acquire(*next.record(), status);
                check(status == LockFreeHashMapOk && reused != nullptr, "reuse after saturated observation");
                pool.release(reused);
            }
            check(pool.shrink().m_status == LockFreeHashMapOk && pool.stats().closedCapacity == 0,
                "post-saturation activity restarts the idle interval");
            waitForIdle();
        }
        check(pool.shrink().m_status == LockFreeHashMapOk && pool.stats().closedCapacity == 1,
            "one block is closed and awaits a grace period");
        LockFreeHashMapShrinkPolicy policy;
        if (mode != 0)
        {
            // 异常应禁止新的关闭决策，但不能阻断已关闭块的释放。
            policy = [](const LockFreeHashMapShrinkContext&) -> LockFreeHashMapShrinkDecision
            {
                throw 17;
            };
        }
        pool.setPolicies(LockFreeHashMapGrowPolicy(), policy);
        LockFreeHashMapResult result = pool.shrink();
        const LockFreeHashMapPoolStats stats = pool.stats();
        check(result.m_status == (mode ? LockFreeHashMapUserException : LockFreeHashMapOk) &&
            result.m_count == 1 && stats.capacity == 0 && stats.closedCapacity == 0 && stats.budget == 0,
            "pending release completes when policy is absent or throws");
    }
}

void LockFreeHashMapPoolTests::shrinking()
{
    typedef LockFreeHashMapPoolTestValue Value;
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = 512;
    // 每次只按六十四槽增长，以便验证多个独立批次的释放
    config.growPolicy = [](const LockFreeHashMapGrowContext& context) -> size_t
    {
        (void)context;
        return 64;
    };
    // 连续空闲至少两毫秒，允许多次维护释放完整批次
    config.shrinkPolicy = [](const LockFreeHashMapShrinkContext& context) -> LockFreeHashMapShrinkDecision
    {
        return LockFreeHashMapShrinkDecision(context.currentCapacity, 2);
    };
    LockFreeHashMapPool<Value> pool;
    check(pool.initialize(config) == LockFreeHashMapOk, "shrink pool initialization");
    std::vector<LockFreeHashMapPoolSlot<Value>*> slots;
    slots.reserve(256);
    {
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "池测试操作已取得保护记录");
        LockFreeHashMapStatus status;
        for (size_t i = 0; i < 256; ++i)
        {
            slots.push_back(pool.acquire(*guard.record(), status));
            check(slots.back() != nullptr, "four blocks published");
        }
        for (size_t i = 0; i < slots.size(); ++i)
        {
            pool.release(slots[i]);
        }
    }
    check(pool.stats().capacity == 256, "capacity before automatic shrink");
    check(pool.shrink().m_status == LockFreeHashMapOk && pool.stats().closedCapacity == 0, "first observation starts idle time");
    waitForIdle();
    {
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "池测试操作已取得保护记录");
        LockFreeHashMapStatus status;
        for (size_t i = 0; i < slots.size(); ++i)
        {
            slots[i] = pool.acquire(*guard.record(), status);
            check(slots[i] != nullptr && status == LockFreeHashMapOk, "空闲计时重置前每个槽确实重新使用");
        }
        for (size_t i = 0; i < slots.size(); ++i)
        {
            pool.release(slots[i]);
        }
    }
    check(pool.shrink().m_status == LockFreeHashMapOk && pool.stats().capacity == 256 && pool.stats().closedCapacity == 0, "reuse resets continuous idle interval even when occupancy returns to zero");
    waitForIdle();
    const LockFreeHashMapResult closing = pool.shrink();
    check(closing.m_status == LockFreeHashMapOk && closing.m_count == 0 && pool.stats().closedCapacity == 192,
        "close three idle blocks before releasing their budget");
    const LockFreeHashMapResult released = pool.shrink();
    check(released.m_status == LockFreeHashMapOk && released.m_count == 192 && pool.stats().capacity == 64 && pool.stats().budget == 64 && pool.stats().successfulGrowCount == 3, "three idle blocks freed with floor and history preserved");
#ifndef LOCKFREEHASHMAP_TEST_SINGLE_THREAD
    std::atomic<bool> finish(false), active(false), maintaining(false), progressed(false);
    LOCKFREEHASHMAP_TEST_ALIGN_64 std::atomic<uint64_t> errors(0);
    // 主线程是唯一 shrink 调用者；工作线程并发申请、归还和读取统计
    LockFreeHashMapTestThread worker([&]()
    {
        LockFreeHashMapPoolSlot<Value>* batch[129] = {};
        bool firstBatch = true;
        while (!finish.load())
        {
            // 在申请之前记录本批所属阶段，归还并读完统计后才能报告本批进展。
            const bool duringMaintenance = maintaining.load();
            bool releasedAny = false;
            LockFreeHashMapEpochGuard guard(pool.epoch());
            if (guard.record() == nullptr)
            {
                continue;
            }
            LockFreeHashMapStatus status;
            for (size_t i = 0; i < 129; ++i)
            {
                batch[i] = pool.acquire(*guard.record(), status);
                if (batch[i] == nullptr)
                {
                    if (firstBatch || status != LockFreeHashMapCapacityLimit)
                    {
                        errors.fetch_add(1);
                    }
                }
                else
                {
                    if (status != LockFreeHashMapOk || batch[i]->m_kind.load() != 0 || batch[i]->m_retired.load() != 0)
                    {
                        errors.fetch_add(1);
                        batch[i] = nullptr;
                        continue;
                    }
                    ::new (static_cast<void*>(&batch[i]->m_payload)) Value(i + 91);
                    batch[i]->m_kind.store(1);
                }
            }
            for (size_t i = 0; i < 129; ++i)
            {
                if (batch[i] != nullptr)
                {
                    if (batch[i]->payload()->m_value != i + 91)
                    {
                        errors.fetch_add(1);
                    }
                    pool.release(batch[i]);
                    releasedAny = true;
                }
            }
            if (pool.stats().budget > 512)
            {
                errors.fetch_add(1);
            }
            if (duringMaintenance && releasedAny)
            {
                progressed.store(true);
            }
            firstBatch = false;
            active.store(true);
        }
    });
    try
    {
        const uint64_t start = releaseTime();
        check(start != 0, "monotonic clock available for allocation worker");
        while (!active.load() && releaseTime() - start < 5000)
        {
            std::this_thread::yield();
        }
        check(active.load(), "allocation worker has completed its first real cycle before maintenance stress");
        // 第一次维护结束后再开启观察，之前启动的批次不能作为成功证据。
        check(pool.shrink().m_status == LockFreeHashMapOk, "first concurrent shrink completes without a policy error");
        maintaining.store(true);
        const uint64_t maintenanceStart = releaseTime();
        check(maintenanceStart != 0, "monotonic clock available during maintenance");
        for (size_t i = 0; i < 1000; ++i)
        {
            check(pool.shrink().m_status == LockFreeHashMapOk, "concurrent shrink completes without a policy error");
        }
        // 不能只把进入维护阶段以前的成功当作并发期间的进展。
        while (!progressed.load() && releaseTime() - maintenanceStart < 5000)
        {
            check(pool.shrink().m_status == LockFreeHashMapOk, "concurrent shrink completes without a policy error");
            std::this_thread::yield();
        }
        check(progressed.load(), "new allocation batch finishes during concurrent maintenance");
        check(pool.shrink().m_status == LockFreeHashMapOk, "maintenance completes after worker progress");
        finish.store(true);
        worker.join();
    }
    catch (...)
    {
        finish.store(true);
        worker.join();
        throw;
    }
    check(errors.load() == 0 && pool.stats().capacity >= 64, "allocation and stats progress during maintenance");
#endif
}

void LockFreeHashMapPoolTests::pausedDestructor()
{
    typedef LockFreeHashMapPoolTestValue Value;
    typedef LockFreeHashMapPoolSlot<Value> Slot;
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = 64;
    config.maximumCapacity = 128;
    LockFreeHashMapPool<Value> pool;
    check(pool.initialize(config) == LockFreeHashMapOk, "paused collector pool initialized");
    Slot* retired[64] = {};
    Slot* active[64] = {};
    {
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "paused collector setup guard available");
        for (size_t i = 0; i < 64; ++i)
        {
            LockFreeHashMapStatus status;
            retired[i] = pool.acquire(*guard.record(), status);
            check(retired[i] != nullptr, "paused collector initial allocation");
            ::new (static_cast<void*>(&retired[i]->m_payload)) Value(i);
            retired[i]->m_kind.store(1);
            pool.retire(retired[i]);
        }
    }
    LockFreeHashMapTestThread collector;
    Value::s_entered.store(false);
    Value::s_resume.store(false);
    Value::s_pause.store(0);
    try
    {
        collector = LockFreeHashMapTestThread([&]()
        {
            pool.reclaim();
        });
        waitForPause(Value::s_entered);
        {
            LockFreeHashMapEpochGuard guard(pool.epoch());
            check(guard.record() != nullptr, "other allocator enters while collector pauses");
            for (size_t i = 0; i < 64; ++i)
            {
                LockFreeHashMapStatus status;
                active[i] = pool.acquire(*guard.record(), status);
                check(active[i] != nullptr, "other allocator completes while collector pauses");
                for (size_t j = 0; j < 64; ++j)
                {
                    check(active[i] != retired[j], "claimed retirement is never reused before destruction");
                }
                ::new (static_cast<void*>(&active[i]->m_payload)) Value(i + 1000);
                active[i]->m_kind.store(1);
            }
            LockFreeHashMapStatus status;
            check(pool.acquire(*guard.record(), status) == nullptr && pool.stats().budget == 128,
                "paused collector consumes hard budget and full pool returns");
            Value::s_resume.store(true);
            collector.join();
            Value::s_pause.store(-1);
            for (size_t i = 0; i < 64; ++i)
            {
                check(active[i]->payload()->m_value == i + 1000, "new block payload stays intact after collector resumes");
                pool.release(active[i]);
            }
        }
        pool.reclaim();
        check(Value::s_live.load() == 0 && pool.stats().occupied == 0, "resumed collector releases every old value");
    }
    catch (...)
    {
        Value::s_resume.store(true);
        Value::s_pause.store(-1);
        collector.join();
        throw;
    }
}

void LockFreeHashMapPoolTests::overlappingReclaim(size_t capacity)
{
    typedef LockFreeHashMapPoolTestValue Value;
    typedef LockFreeHashMapPoolSlot<Value> Slot;
    LockFreeHashMapPoolConfig config;
    config.initialCapacity = capacity;
    config.maximumCapacity = capacity;
    LockFreeHashMapPool<Value> pool;
    check(pool.initialize(config) == LockFreeHashMapOk, "overlapping reclaim pool initialized");
    // 只有一个固定块，整个场景不执行缩容。保留块地址，不在退役后使用槽地址。
    LockFreeHashMapPoolBlock<Value>* block = nullptr;
    {
        LockFreeHashMapEpochGuard guard(pool.epoch());
        check(guard.record() != nullptr, "overlapping reclaim setup protected");
        for (size_t i = 0; i < 32; ++i)
        {
            LockFreeHashMapStatus status;
            Slot* slot = pool.acquire(*guard.record(), status);
            check(slot != nullptr, "old half word allocated");
            if (i == 0)
            {
                block = slot->m_block;
            }
            ::new (static_cast<void*>(&slot->m_payload)) Value(i);
            slot->m_kind.store(1);
            pool.retire(slot);
        }
    }
    LockFreeHashMapTestThread collector;
    Value::s_entered.store(false);
    Value::s_resume.store(false);
    Value::s_pause.store(0);
    try
    {
        // 无参数回收者独占旧半字后停在首个析构，不持有其他线程完成所需的唯一权限
        collector = LockFreeHashMapTestThread([&]()
        {
            pool.reclaim();
        });
        waitForPause(Value::s_entered);
        {
            LockFreeHashMapEpochGuard guard(pool.epoch());
            check(guard.record() != nullptr, "new retirement publisher remains admitted");
            for (size_t i = 0; i < 32; ++i)
            {
                LockFreeHashMapStatus status;
                Slot* slot = pool.acquire(*guard.record(), status);
                check(slot != nullptr && slot->m_block == block && slot->m_index >= 32 && slot->m_index < 64,
                    "new half word shares bitmap without reusing claimed old slots");
                ::new (static_cast<void*>(&slot->m_payload)) Value(i + 1000);
                slot->m_kind.store(1);
                pool.retire(slot);
            }
        }
        check(pool.reclaim() == 0 && Value::s_live.load() == 64 && pool.stats().retired == 64,
            "second collector returns every unsafe retirement bit while first collector pauses");
        if (capacity > 1024)
        {
            check(block->m_pendingSlots.load() == 64 && block->retiredHint() != 0,
                "claimed and deferred retirements remain counted");
        }
        Value::s_resume.store(true);
        collector.join();
        Value::s_pause.store(-1);
        if (capacity > 1024)
        {
            check(block->m_pendingSlots.load() == 32 && block->retiredHint() != 0,
                "old collector subtracts exactly its completed retirements");
        }
        check(Value::s_live.load() == 32 && pool.reclaim() == 32,
            "old word owner preserves all newly published retirement bits");
        check(Value::s_live.load() == 0 && pool.stats().occupied == 0 && pool.stats().retired == 0,
            "both word generations are reclaimed exactly once");
        if (capacity > 1024)
        {
            check(block->m_pendingSlots.load() == 0 && block->retiredHint() == 0,
                "idle block skips scanning after both generations complete");
        }
    }
    catch (...)
    {
        Value::s_resume.store(true);
        Value::s_pause.store(-1);
        collector.join();
        throw;
    }
}

int LockFreeHashMapPoolTests::run()
{
    try
    {
        // 先初始化标准输出，避免将流的首次内部申请算作测试泄漏
        std::cout << "POOL_BEGIN" << std::endl;
        LockFreeHashMapPoolTestAllocation::s_tracking = true;
        warmRuntime();
        int64_t before = LockFreeHashMapPoolTestAllocation::s_live.load();
        boundaries();
        std::cout << "POOL_STAGE boundaries delta=" << LockFreeHashMapPoolTestAllocation::s_live.load() - before << std::endl;
        exceptions();
        std::cout << "POOL_STAGE exceptions delta=" << LockFreeHashMapPoolTestAllocation::s_live.load() - before << std::endl;
        policies();
        policyBoundaries();
        finishClosing();
        std::cout << "POOL_STAGE policies delta=" << LockFreeHashMapPoolTestAllocation::s_live.load() - before << std::endl;
#ifndef LOCKFREEHASHMAP_TEST_SINGLE_THREAD
        growthDuringRelease();
        paused();
        std::cout << "POOL_STAGE paused delta=" << LockFreeHashMapPoolTestAllocation::s_live.load() - before << std::endl;
        pausedDestructor();
        std::cout << "POOL_STAGE pausedDestructor delta=" << LockFreeHashMapPoolTestAllocation::s_live.load() - before << std::endl;
        overlappingReclaim(64);
        overlappingReclaim(1025);
        std::cout << "POOL_STAGE overlappingReclaim delta=" << LockFreeHashMapPoolTestAllocation::s_live.load() - before << std::endl;
        contention();
        std::cout << "POOL_STAGE contention delta=" << LockFreeHashMapPoolTestAllocation::s_live.load() - before << std::endl;
        idleAfterPolicy();
#endif
        shrinking();
        std::cout << "POOL_STAGE shrinking delta=" << LockFreeHashMapPoolTestAllocation::s_live.load() - before << std::endl;
        check(LockFreeHashMapPoolTestValue::s_live.load() == 0 && LockFreeHashMapTestThread::failures() == 0, "payload and thread resources released");
#ifndef LOCKFREEHASHMAP_TEST_SINGLE_THREAD
        std::cout << "THREADS_COMPLETE id=pool" << std::endl;
#else
        std::cout << "NOT_RUN subcase=pool_threads reason=single_thread_host" << std::endl;
#endif
        check(LockFreeHashMapPoolTestAllocation::s_live.load() == before, "complete module allocation delta is zero");
        std::cout << "POOL_ALLOCATION_DELTA " << LockFreeHashMapPoolTestAllocation::s_live.load() - before << std::endl;
    }
    catch (LockFreeHashMapTestFailure)
    {
        // check 已记录一次失败，仍须解除未消费的故障注入。
        LockFreeHashMapPoolTestAllocation::s_fail.store(-1);
        LockFreeHashMapPoolTestAllocation::s_failSize.store(0);
        LockFreeHashMapPoolTestValue::s_throw.store(false);
    }
    catch (...)
    {
        LockFreeHashMapPoolTestAllocation::s_fail.store(-1);
        LockFreeHashMapPoolTestAllocation::s_failSize.store(0);
        LockFreeHashMapPoolTestValue::s_throw.store(false);
        ++s_failed;
        std::cerr << "POOL_FAILURE unexpected module exception" << std::endl;
    }
    std::cout << "MODULE_RESULT id=pool checks=" << s_checks << " failed=" << s_failed << std::endl;
    return s_failed == 0 && std::cout.good() ? 0 : 1;
}

#ifndef LOCKFREEHASHMAP_POOL_NO_MAIN
/** 执行独立模块，拒绝未定义的编号
@param [in] argc 参数数量
@param [in] argv 无参数或仅传入 1 运行完整模块
@return 成功为零，非法参数为 2，检查失败为非零
*/
int main(int argc, char** argv)
{
    if (argc != 1 && (argc != 2 || argv[1][0] != '1' || argv[1][1] != 0))
    {
        return 2;
    }
    return LockFreeHashMapPoolTests::run();
}
#endif