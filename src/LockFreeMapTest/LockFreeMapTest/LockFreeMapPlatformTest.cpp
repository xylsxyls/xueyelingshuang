#include "LockFreeMapTest.h"
#include "LockFreeMap/LockFreeMapAPI.h"

/** 检查真实目标原子宽度、释放后坐标复用及 Wasm 堆申请失败
@return 全部适用的公开合同通过时返回零
*/
int LockFreeMapPlatform()
{
    std::atomic<void*> pointer(nullptr);
    std::atomic<size_t> size(0);
    std::atomic<uint64_t> wide(0);
    std::atomic<uint32_t> word(0);

    const bool supported = pointer.is_lock_free() && size.is_lock_free() && wide.is_lock_free() && word.is_lock_free();
    int failures = supported ? 0 : 1;
    std::fprintf(LockFreeMapTestReport::m_file, "atomics,pointer=%d,size=%d,uint64=%d,uint32=%d,pointer_bytes=%llu,value_alignment=%llu\n",
        pointer.is_lock_free() ? 1 : 0, size.is_lock_free() ? 1 : 0, wide.is_lock_free() ? 1 : 0, word.is_lock_free() ? 1 : 0,
        static_cast<unsigned long long>(sizeof(void*)), static_cast<unsigned long long>(std::alignment_of<long double>::value));
    try
    {
        // 直接检查跨越首尾的槽数组；仅对启用了缓存行对齐的后端要求 64 字节边界。
        LockFreeMapPoolBlock<int> block(17);
        if (block.m_slots == nullptr || block.m_count != 17 ||
            (LockFreeMapPoolBlock<int>::kAlignmentPadding != 0 && reinterpret_cast<uintptr_t>(block.m_slots) % 64 != 0))
        {
            return 1;
        }
        for (size_t position = 0; position < block.m_count; ++position)
        {
            const LockFreeMapPoolSlot<int>& slot = block.m_slots[position];
            failures += slot.m_block != &block || slot.m_references.load() != 0 || slot.m_version != 0;
        }
        // 使用当前平台基本对齐要求检查实际载荷地址
        LockFreeMap<int, long double> aligned;
        for (int key = 0; key < 128; ++key)
        {
            failures += !aligned.set(key, static_cast<long double>(key) + 0.25L);
        }
        int nextKey = 0;
        /** 检查每个借用值的地址对齐及独立预期内容，累计失败
        @param [in] key 当前受保护条目的键，仅回调期间借用
        @param [in] value 本次输入值；引用仅在当前回调期间借用，不向外保存
        */
        const size_t visited = aligned.forEach([&failures, &nextKey](const int& key, const long double& value) -> void
        {
            failures += reinterpret_cast<uintptr_t>(&value) % std::alignment_of<long double>::value != 0;
            failures += key != nextKey++;
            failures += value != static_cast<long double>(key) + 0.25L;
        });
        failures += visited != 128 || nextKey != 128;
        aligned.clearAndFreeMemory();
        failures += aligned.retainedNodeCount() != 0 || aligned.retainedValueCount() != 0;
        LockFreeMap<int, int> map;
        failures += map.lockFreeMapAtomicsSupported() != supported;
        for (int cycle = 0; cycle < 100; ++cycle)
        {
            // 改变外部静止释放后实际存在的目录和槽坐标
            const int count = cycle % 37 + 1;
            for (int key = 0; key < count; ++key)
            {
                failures += !map.set(key, cycle);
                failures += !map.set(key, cycle + 1);
            }
            int key = -1, value = -1;
            LockFreeMapToken token;
            failures += map.lockFreeMapLast(key, value, token) != LOCK_FREE_MAP_OK;
            failures += key != count - 1 || value != cycle + 1 || !token.m_identity || token.m_version == 0;
            map.clearAndFreeMemory();
            failures += !map.empty();
            failures += !map.set(count - 1, cycle + 2);
            failures += map.lockFreeMapUpdate(count - 1, token, 0) != LOCK_FREE_MAP_CONFLICT;
            LockFreeMapToken next;
            value = -1;
            failures += map.size() != 1 || map.lockFreeMapGet(count - 1, value, next) != LOCK_FREE_MAP_OK ||
                value != cycle + 2 || !next.m_identity || next.m_version == 0 ||
                (next.m_identity == token.m_identity && next.m_version == token.m_version);
            failures += map.lockFreeMapUpdate(count - 1, next, cycle + 3) != LOCK_FREE_MAP_COMMITTED ||
                map.value(count - 1) != cycle + 3;
            map.clearAndFreeMemory();
            failures += !map.empty() || map.retainedNodeCount() != 0 || map.retainedValueCount() != 0;
        }
#ifdef LOCK_FREE_MAP_TEST_FIXED_HEAP
        // 本程序使用真实固定 16 MiB Wasm 堆，不模拟分配器
        // 请求的批次无法容纳，必须返回申请失败
        LockFreeMapConfig config;
        config.values.initialCapacity = 10000000;
        config.values.maximumCapacity = 10000000;
        const LockFreeMapStatus status = map.lockFreeMapConfigure(config);
        failures += status != LOCK_FREE_MAP_ALLOCATION_FAILURE;
        failures += !map.set(7, 9);
        int value = 0;
        failures += !map.get(7, value) || value != 9;

#endif
    }
    catch (...)
    {
        ++failures;
    }

    return failures == 0 ? 0 : 1;
}