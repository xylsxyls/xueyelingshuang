#include "LockFreeMapTest.h"
#include "LockFreeMapHeadersTest.h"

LockFreeMapTestBucket::LockFreeMapTestBucket() :
m_accepting(true),
m_permits(0)
{

}

bool LockFreeMapTestBucket::post(int value)
{
    if (!m_accepting.load())
    {
        return false;
    }
    try
    {
        if (!m_tasks.push(value))
        {
            return false;
        }
    }
    catch (...)
    {
        return false;
    }
    m_permits.fetch_add(1);
    return true;
}

/** 四库真实公开头共存及独立实例检查
@return 模板、接口冲突或独立实例失败时返回非零
*/
int LockFreeMapHeaders()
{
    try
    {
        // 准入仍开放但底层发布失败时，适配器不能伪造接纳或增加通知许可。
        LockFreeMapTestBucket unavailable;
        unavailable.m_tasks.destroy();
        if (unavailable.post(7) || unavailable.m_permits.load() != 0)
        {
            return 9;
        }
        LockFreeMap<int, std::shared_ptr<std::string>> ordered;
        LockFreeHashMap<int, std::shared_ptr<std::string>> hashed;
        std::shared_ptr<std::string> value(new std::string("owned"));
        if (!ordered.set(1, value) || !hashed.set(1, value))
        {
            return 1;
        }
        ordered.clearAndFreeMemory();
        std::shared_ptr<std::string> saved;
        if (!ordered.empty() || !hashed.contains(1) || !hashed.get(1, saved) ||
            !saved || saved != value || *saved != "owned")
        {
            return 2;
        }
        LockFreeMap<int, std::shared_ptr<LockFreeMapTestBucket>> buckets;
        std::shared_ptr<LockFreeMapTestBucket> bucket(new LockFreeMapTestBucket), producer;
        LockFreeMapToken token;
        if (!buckets.set(2, bucket) || buckets.lockFreeMapGet(2, producer, token) != LOCK_FREE_MAP_OK)
        {
            return 4;
        }
        if (!token.m_identity || token.m_version == 0 || producer != bucket || !producer->post(42) || producer->m_permits.load() != 1)
        {
            return 5;
        }
        int task = 0;
        if (!bucket->m_tasks.pop(&task) || task != 42)
        {
            return 6;
        }
        bucket->m_permits.fetch_sub(1);
        // 受控时序：生产者先借用引用
        // 拥有者先关闭准入，再移除观察到的空桶
        // 并发关闭和提交需要上层的在途生产者协议
        bucket->m_accepting.store(false);
        if (buckets.tryEraseIf(2, token, true, false) != LOCK_FREE_MAP_COMMITTED || producer->post(99) ||
            producer->m_permits.load() != 0 || producer->m_tasks.pop(&task) || buckets.contains(2) || !buckets.empty())
        {
            return 7;
        }
        bucket.reset();
        std::shared_ptr<LockFreeMapTestBucket> next(new LockFreeMapTestBucket), actual;
        LockFreeMapToken current;
        if (!buckets.insert(2, next) || buckets.tryEraseIf(2, token, true, false) != LOCK_FREE_MAP_CONFLICT ||
            buckets.size() != 1 || buckets.lockFreeMapGet(2, actual, current) != LOCK_FREE_MAP_OK || actual != next ||
            current.m_identity != token.m_identity || current.m_version == 0 || current.m_version == token.m_version)
        {
            return 8;
        }
        return 0;
    }
    catch (...)
    {
        return 3;
    }
}