template <typename Pool>
void SemaphoreTests::checkPool(const Pool& pool, size_t initial)
{
    check(pool.initializationResult().status == SEMAPHORE_OK, "test pool initialization");
    const SemaphorePoolStats stats = pool.statistics();
    check(stats.capacity == initial && stats.freeCapacity == initial && stats.retiredCapacity == 0 &&
            stats.reservedCapacity == 0 && stats.successfulGrowCount == 0,
        "test pool initial capacity and allocation balance");
}