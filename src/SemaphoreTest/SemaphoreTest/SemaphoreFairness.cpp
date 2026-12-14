#include "SemaphoreTests.h"
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
#include "SemaphoreTestHooks.h"
#endif
#include <algorithm>
#include <cstdio>

bool SemaphoreTests::fairness(int32_t id)
{
    if (id == 82)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        SemaphorePoolConfig config;
        config.initialCapacity = 64;
        config.maxCapacity = 64;
        SemaphoreTestEventPool pool(config);
        SemaphoreTests::checkPool(pool, config.initialCapacity);
        SemaphoreEventRecord* records[64] = {};
        for (size_t index = 0; index < 64; ++index)
        {
            const SemaphoreResult admitted = pool.begin(records[index]);
            check(admitted.status == SEMAPHORE_OK && !admitted.committed && records[index] != nullptr,
                "event admission");
        }
        for (size_t turn = 0; turn < 4096; ++turn)
        {
            const size_t chosen = turn % 64;
            const SemaphoreResult sent = pool.notify(false);
            check(sent.status == SEMAPHORE_OK && sent.committed, "one event delivered");
            for (size_t index = 0; index < 64; ++index)
            {
                check(records[index]->m_state.load() == (index == chosen ? 1u : 0u),
                    "new arrivals cannot repeatedly bypass an older event waiter");
            }
            check(pool.finish(records[chosen]), "oldest event consumed");
            const SemaphoreResult admitted = pool.begin(records[chosen]);
            check(admitted.status == SEMAPHORE_OK && !admitted.committed && records[chosen] != nullptr,
                "completed waiter joins again");
        }
        for (size_t index = 0; index < 64; ++index)
        {
            check(!pool.finish(records[index]), "cancel remaining event registration");
        }
        size_t released = 0;
        check(pool.maintain(released).status == SEMAPHORE_OK && pool.statistics().freeCapacity == 64,
            "event fairness records reclaimed");
        return true;
#else
        return false;
#endif
    }
    if (id == 83)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        {
            SemaphorePoolConfig config;
            config.initialCapacity = 64;
            config.maxCapacity = 64;
            std::atomic<uint64_t> state(0);
            SemaphoreTestCountPool queue(state, config);
            SemaphoreTests::checkPool(queue, config.initialCapacity);
            SemaphoreWake wake;
            check(wake.initializationResult().status == SEMAPHORE_OK, "test wake initialization");
            SemaphoreEventRecord* records[64] = {};
            for (size_t index = 0; index < 64; ++index)
            {
                const SemaphoreResult admitted = queue.begin(records[index], false);
                check(admitted.status == SEMAPHORE_OK && !admitted.committed && records[index] != nullptr,
                    "count admission");
            }
            for (size_t turn = 0; turn < 4096; ++turn)
            {
                const size_t chosen = turn % 64;
                const SemaphoreResult sent = queue.signal(state, wake);
                check(sent.status == SEMAPHORE_OK && sent.committed, "count FIFO delivery");
                for (size_t index = 0; index < 64; ++index)
                {
                    check(records[index]->m_state.load() == (index == chosen ? 1u : 0u),
                        "every admitted count waiter progresses before newer arrivals");
                }
                check(queue.finish(records[chosen]), "delivered count consumed");
                const SemaphoreResult admitted = queue.begin(records[chosen], false);
                check(admitted.status == SEMAPHORE_OK && !admitted.committed && records[chosen] != nullptr,
                    "count waiter joins again");
            }
            for (size_t index = 0; index < 64; ++index)
            {
                check(!queue.finish(records[index]), "count FIFO remainder cancelled");
            }
            check(state.load() == 0, "empty registration chain restores the direct count representation");
            // 模拟取消已经赢得状态竞争、等待者尚未摘链。验证全取消、单个及多个合格接收者。
            for (size_t active = 0; active <= 2; ++active)
            {
                for (size_t index = 0; index < 4; ++index)
                {
                    const SemaphoreResult add = queue.begin(records[index], false);
                    check(add.status == SEMAPHORE_OK && !add.committed && records[index] != nullptr,
                        "register a cancellation prefix");
                }
                for (size_t index = active; index < 4; ++index)
                {
                    uint32_t waiting = 0;
                    check(records[index]->m_state.compare_exchange_strong(waiting, 2), "cancel before detachment");
                }
                const SemaphoreResult post = queue.signal(state, wake);
                check(post.status == SEMAPHORE_OK && post.committed, "publish past cancelled prefix");
                for (size_t index = 0; index < 4; ++index)
                {
                    const bool received = queue.finish(records[index]);
                    check(received == (active != 0 && index == 0), "only the oldest live waiter receives");
                }
                SemaphoreEventRecord* probe = nullptr;
                const SemaphoreResult permit = queue.begin(probe, true);
                check(probe == nullptr && permit.committed == (active == 0) &&
                        permit.status == (active == 0 ? SEMAPHORE_OK : SEMAPHORE_TIMEOUT) &&
                        state.load() == 0 && queue.statistics().freeCapacity == 64,
                    "only a fully cancelled chain leaves one permit");
            }
            SemaphoreEventRecord* first = nullptr;
            SemaphoreEventRecord* second = nullptr;
            const SemaphoreResult firstJoin = queue.begin(first, false);
            const SemaphoreResult secondJoin = queue.begin(second, false);
            check(firstJoin.status == SEMAPHORE_OK && !firstJoin.committed && first != nullptr &&
                secondJoin.status == SEMAPHORE_OK && !secondJoin.committed && second != nullptr && first != second,
                "paused publisher admissions");
            SemaphoreTestGate gate(4);
            SemaphoreResult sent;
            SemaphoreTestThreads publishers;
            /** 发布并保存结果，暂停点保留发布者的读者保护以检查记录寿命
            */
            publishers.start([&]()
            {
                sent = queue.signal(state, wake);
            });
            const bool paused = gate.reached();
            const bool detached = queue.statistics().retiredCapacity == 1;
            const bool firstReceived = queue.finish(first);
            const SemaphoreResult another = queue.signal(state, wake);
            const bool secondReceived = queue.finish(second);
            SemaphoreEventRecord* reused = nullptr;
            const SemaphoreResult joined = queue.begin(reused, false);
            const bool protectedAddress = reused != nullptr && reused != first && reused != second;
            const bool cancelled = reused != nullptr && !queue.finish(reused);
            gate.release();
            publishers.join();
            check(paused && detached && firstReceived && another.status == SEMAPHORE_OK && another.committed &&
                secondReceived && sent.status == SEMAPHORE_OK && sent.committed,
                "paused publisher does not block subsequent handoffs");
            check(joined.status == SEMAPHORE_OK && !joined.committed && protectedAddress && cancelled &&
                    state.load() == 0, "third admission is independent and cancellable while publisher is paused");
            size_t released = 0;
            check(queue.maintain(released).status == SEMAPHORE_OK && queue.statistics().freeCapacity == 64,
                "count FIFO and paused publisher records reclaimed");
        }
        for (int32_t prepared = 0; prepared != 2; ++prepared)
        {
            Semaphore sem;
            if (prepared != 0)
            {
                check(sem.prepareSignalAndWait().status == SEMAPHORE_OK, "prepared handoff backend");
            }
            SemaphoreTestGate gate(8);
            SemaphoreResult received;
            SemaphoreTestThreads threads;
            /** 等待已登记线程的专属许可，结果在join之后由主线程核对
            */
            threads.start([&]()
            {
                received = sem.waitResult(2000);
            });
            const bool registered = gate.reached();
            const SemaphoreResult first = sem.trySignal();
            const bool preserved = countEmpty(sem);
            const SemaphoreResult second = sem.trySignal();
            const bool subsequent = sem.wait(100);
            gate.release();
            threads.join();
            check(registered && first.status == SEMAPHORE_OK && first.committed && preserved &&
                second.status == SEMAPHORE_OK && second.committed && subsequent,
                "reserved handoff prevents barging without blocking subsequent permits");
            check(received.status == SEMAPHORE_OK && received.committed && countEmpty(sem),
                "paused admitted waiter receives exactly its own permit");
            const SemaphorePoolStats stats = sem.countPoolStatistics();
            check(stats.capacity == stats.freeCapacity && stats.retiredCapacity == 0, "count handoff records reclaimed");
        }
        return true;
#else
        return false;
#endif
    }
    if (id == 84)
    {
        // 发布线程也立即尝试消费，构造正在运行的线程与已睡眠消费者的真实竞争。
        // 每个消费者持续参与到同一截止时间，不用固定配额迫使较快者提前退出。
        const size_t count = 8;
        Semaphore sem, ready, start;
        std::atomic<bool> stop(false);
        uint64_t completed[count] = {};
        double maximumGap[count] = {};
        double last[count] = {};
        uint64_t afterStop[count] = {};
        double started = 0;
        SemaphoreTestThreads threads;
        try
        {
            for (size_t index = 0; index < count; ++index)
            {
                /** 持续消费至统一停止点，按独占下标记录次数和最长推进间隔
                */
                threads.start([&, index]()
                {
                    check(ready.signal(), "fairness ready publication");
                    check(start.wait(5000), "fairness start barrier");
                    last[index] = started;
                    while (!stop.load())
                    {
                        const SemaphoreResult result = sem.waitResult(50);
                        check((result.status == SEMAPHORE_OK && result.committed) ||
                            (result.status == SEMAPHORE_TIMEOUT && !result.committed), "fairness wait result");
                        if (result.committed)
                        {
                            const double current = now();
                            // 以首次观察到提交的时刻归类，发布停止标志前后的停调不能改变窗口。
                            if (current >= started + 2000)
                            {
                                ++afterStop[index];
                                break;
                            }
                            maximumGap[index] = (std::max)(maximumGap[index], current - last[index]);
                            last[index] = current;
                            ++completed[index];
                        }
                    }
                });
            }
            for (size_t index = 0; index < count; ++index)
            {
                check(ready.wait(5000), "fairness worker ready");
            }
            started = now();
            for (size_t index = 0; index < count; ++index)
            {
                check(start.signal(), "fairness start");
            }
            uint64_t published = 0;
            uint64_t hot = 0;
            do
            {
                check(sem.signal(), "fairness publish");
                ++published;
                const SemaphoreResult probe = sem.waitResult(0);
                check((probe.status == SEMAPHORE_OK && probe.committed) ||
                    (probe.status == SEMAPHORE_TIMEOUT && !probe.committed), "fairness probe result");
                if (probe.committed)
                {
                    ++hot;
                }
            } while ((published & 255) != 0 || now() - started < 2000);
            const double ended = started + 2000;
            const double publishElapsed = now() - started;
            stop.store(true);
            const uint64_t observed = published;
            for (size_t index = 0; index < count; ++index)
            {
                check(sem.signal(), "fairness publish");
                ++published;
            }
            threads.join();
            uint64_t total = hot;
            uint64_t late = 0;
            for (size_t index = 0; index < count; ++index)
            {
                total += completed[index];
                late += afterStop[index];
                maximumGap[index] = (std::max)(maximumGap[index], ended - last[index]);
                std::printf("METRIC {\"name\":\"fairness_worker_%u\",\"completed\":%.0f,\"max_gap_ms\":%.3f}\n",
                    static_cast<unsigned>(index), static_cast<double>(completed[index]), maximumGap[index]);
                check(completed[index] != 0, "every persistent consumer makes progress");
                check(maximumGap[index] < 1000, "no consumer stalls for an entire one-second observation window");
            }
            uint64_t drained = 0;
            for (;;)
            {
                const SemaphoreResult probe = sem.waitResult(0);
                if (probe.status == SEMAPHORE_TIMEOUT && !probe.committed)
                {
                    break;
                }
                check(probe.status == SEMAPHORE_OK && probe.committed && drained < published, "fairness drain result");
                ++drained;
            }
            std::printf("METRIC exit_permits=%.0f after_stop=%.0f drained=%.0f\n",
                static_cast<double>(published - observed), static_cast<double>(late), static_cast<double>(drained));
            check(total + late + drained == published, "fairness workload exact permit accounting");
            std::printf("METRIC {\"name\":\"fairness_total\",\"published\":%.0f,\"hot_consumer\":%.0f,\"elapsed_ms\":%.3f}\n",
                static_cast<double>(observed), static_cast<double>(hot), publishElapsed);
            return true;
        }
        catch (...)
        {
            // 主线程失败时先结束持续循环，再由线程所有者回收，避免异常路径无限join。
            stop.store(true);
            throw;
        }
    }
    if (id == 86)
    {
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        for (size_t threshold = 0; threshold <= 1; ++threshold)
        {
            size_t evaluations = 0;
            SemaphorePoolConfig policy;
            policy.initialCapacity = 1;
            policy.maxCapacity = 3;
            policy.freeThreshold = threshold;
            /** 记录策略评估次数，每次只请求新增一条记录
            @param [in] context 容量快照，本策略不使用
            @return 期望新增一条记录
            */
            policy.grow = [&](const SemaphoreGrowContext& context)
            {
                (void)context;
                ++evaluations;
                return size_t(1);
            };
            std::atomic<uint64_t> state(0);
            SemaphoreTestCountPool pool(state, policy);
            SemaphoreTests::checkPool(pool, policy.initialCapacity);
            SemaphoreEventRecord* first = nullptr;
            SemaphoreEventRecord* second = nullptr;
            check(pool.begin(first, false).status == SEMAPHORE_OK && evaluations == threshold,
                "count pool respects zero and positive free thresholds");
            check(pool.begin(second, false).status == SEMAPHORE_OK && evaluations == threshold + 1,
                "each count registration evaluates growth at most once");
            check(!pool.finish(first) && !pool.finish(second), "policy records cancelled");
        }
        {
            SemaphorePoolConfig policy;
            policy.initialCapacity = 1;
            policy.freeThreshold = 1;
            /** 故意抛出策略异常，验证已取得记录不会因提前增长失败被撤销
            @param [in] context 容量快照，本策略不使用
            @return 无正常返回，由池捕获并记录POLICY
            */
            policy.grow = [](const SemaphoreGrowContext& context) -> size_t
            {
                (void)context;
                throw std::runtime_error("count grow policy");
            };
            std::atomic<uint64_t> state(0);
            SemaphoreTestCountPool pool(state, policy);
            SemaphoreTests::checkPool(pool, policy.initialCapacity);
            SemaphoreEventRecord* record = nullptr;
            check(pool.begin(record, false).status == SEMAPHORE_OK && record != nullptr &&
                pool.statistics().lastGrowStatus == SEMAPHORE_POLICY,
                "failed count pre-growth preserves the admitted record and reports policy status");
            check(!pool.finish(record), "failed pre-growth record recovered");
        }
        Semaphore sem;
        SemaphorePoolConfig config;
        config.initialCapacity = 2;
        config.maxCapacity = 2;
        check(sem.configureCountPool(config).status == SEMAPHORE_OK, "bounded cancellation pool");
        SemaphorePoolConfig invalid = config;
        invalid.maxCapacity = -2;
        check(sem.configureCountPool(invalid).status == SEMAPHORE_INVALID && sem.countPoolStatistics().capacity == 2,
            "invalid count configuration preserves the existing pool");
        SemaphoreConfig priority;
        SemaphoreWaitPolicy waitPolicy;
        waitPolicy.m_promotionMilliseconds = 0;
        check(priority.setWaitPolicy(waitPolicy).status == SEMAPHORE_OK, "immediate priority admission");
        priority.configureCountPool() = config;
        Semaphore cancellation(priority);
        const uint32_t before = SemaphoreTestCountAdmissions();
        for (int32_t index = 0; index < 100; ++index)
        {
            const double start = now();
            const SemaphoreResult result = cancellation.waitResult(35);
            const double duration = now() - start;
            check(result.status == SEMAPHORE_TIMEOUT && !result.committed && duration >= 30 && duration < 500,
                "finite priority waiter cancelled within its original budget");
            check(cancellation.trySignal().committed && cancellation.wait(0) && countEmpty(cancellation),
                "cancelled waiter cannot consume a later permit");
        }
        const SemaphorePoolStats cancelled = cancellation.countPoolStatistics();
        check(SemaphoreTestCountAdmissions() - before == 100 && cancelled.capacity == 2 &&
                cancelled.freeCapacity == 2 && cancelled.retiredCapacity == 0 && cancelled.reservedCapacity == 0,
            "each cancellation actually entered and left the priority queue");
        {
            const uint32_t joined = SemaphoreTestCountAdmissions();
            SemaphoreTestGate gate(5);
            SemaphoreResult result;
            SemaphoreTestThreads threads;
            /** 在超时退出边界暂停等待者，保存交付与取消竞争的最终结果
            */
            threads.start([&]()
            {
                result = cancellation.waitResult(100);
            });
            const bool boundary = gate.reached() && SemaphoreTestCountAdmissions() - joined == 1;
            const SemaphoreResult sent = cancellation.trySignal();
            gate.release();
            threads.join();
            check(boundary && sent.status == SEMAPHORE_OK && sent.committed && result.status == SEMAPHORE_OK &&
                result.committed && countEmpty(cancellation),
                "handoff wins against uncommitted timeout cancellation");
        }
        const SemaphorePoolStats stats = cancellation.countPoolStatistics();
        check(stats.capacity == 2 && stats.freeCapacity == 2 && stats.retiredCapacity == 0 && stats.reservedCapacity == 0,
            "bounded cancellation and handoff leave no records outstanding");
        SemaphorePoolConfig blocked;
        blocked.initialCapacity = 0;
        blocked.maxCapacity = 0;
        check(sem.configureCountPool(blocked).status == SEMAPHORE_OK, "zero capacity count pool");
        check(sem.waitResult(1).status == SEMAPHORE_TIMEOUT, "short competitive wait does not require a record");
        check(sem.waitResult(100).status == SEMAPHORE_CAPACITY, "priority admission failure is observable within the original budget");
        check(sem.trySignal().committed && sem.wait(0), "uncontended count does not need a pool record");
        return true;
#else
        return false;
#endif
    }
    return false;
}