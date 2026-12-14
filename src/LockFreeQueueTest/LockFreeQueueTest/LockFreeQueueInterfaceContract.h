#pragma once

#include "LockFreeQueueProducer.h"
#include "LockFreeQueueAPI.h"
#include <type_traits>

// One compile-time public contract for every native and Wasm test build.
// No platform branch, C wrapper, runtime object or exported symbol is introduced.
typedef LockFreeQueue<int32_t> LockFreeQueueContractType;

// 自建存储和队列数组必须同时满足基本原子对齐及当前标准库中节点池的对齐
static_assert(std::alignment_of<LockFreeQueueContractType>::value >= 8 &&
    std::alignment_of<LockFreeQueueContractType>::value >= std::alignment_of<LockFreeQueueArena<int32_t>>::value,
    "Queue storage must meet both the eight-byte minimum and the alignment of its arena");

static_assert(std::is_same<decltype(&LockFreeQueueContractType::init),
    bool (LockFreeQueueContractType::*)()>::value, "init signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::destroy),
    void (LockFreeQueueContractType::*)()>::value, "destroy signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::clear),
    void (LockFreeQueueContractType::*)()>::value, "clear signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::push),
    bool (LockFreeQueueContractType::*)(const int32_t&)>::value, "push must return committed state");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::tryPush),
    LockFreeQueueResult (LockFreeQueueContractType::*)(const int32_t&, bool, bool)>::value, "tryPush signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::pop),
    bool (LockFreeQueueContractType::*)(int32_t*)>::value, "pop signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::probeReadyEntryPrefix),
    bool (LockFreeQueueContractType::*)(LockFreeQueueEntry<int32_t>**, size_t, size_t&)>::value,
    "Entry prefix probe signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::configureAutomaticMaintenance),
    LockFreeQueueResult (LockFreeQueueContractType::*)(uint32_t, size_t)>::value,
    "Automatic maintenance signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::configureCapacityWait),
    LockFreeQueueResult (LockFreeQueueContractType::*)(uint32_t, uint32_t)>::value,
    "Capacity wait signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::configureConsumerYieldInterval),
    LockFreeQueueResult (LockFreeQueueContractType::*)(uint32_t)>::value,
    "Consumer interval signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::probeReadyEntrySpan),
    bool (LockFreeQueueContractType::*)(LockFreeQueueEntry<int32_t>**, size_t, size_t&)>::value,
    "Entry span signature changed");
static_assert(std::is_same<decltype(LockFreeQueuePoolConfig::m_onGrowth),
    std::function<void(size_t, uint64_t)>>::value, "Growth notification signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::empty),
    bool (LockFreeQueueContractType::*)() const>::value, "empty signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::size),
    uint64_t (LockFreeQueueContractType::*)() const>::value, "size signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::tryInit),
    LockFreeQueueResult (LockFreeQueueContractType::*)()>::value, "tryInit signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::configurePool),
    LockFreeQueueResult (LockFreeQueueContractType::*)(const LockFreeQueuePoolConfig&)>::value,
    "configurePool signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::setGrowPolicy),
    LockFreeQueueResult (LockFreeQueueContractType::*)(const LockFreeQueueGrowPolicy&)>::value,
    "setGrowPolicy signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::setShrinkPolicy),
    LockFreeQueueResult (LockFreeQueueContractType::*)(const LockFreeQueueShrinkPolicy&)>::value,
    "setShrinkPolicy signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::maintain),
    LockFreeQueueMaintenanceResult (LockFreeQueueContractType::*)(size_t)>::value,
    "maintain signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::poolStatistics),
    LockFreeQueuePoolStatistics (LockFreeQueueContractType::*)() const>::value,
    "poolStatistics signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::atomicsLockFree),
    bool (LockFreeQueueContractType::*)() const>::value, "atomicsLockFree signature changed");

static_assert(std::is_default_constructible<LockFreeQueueContractType>::value, "Default construction required");
static_assert(std::is_same<decltype(LockFreeQueuePoolConfig::initialCapacity), size_t>::value,
    "initialCapacity type changed");
static_assert(std::is_same<decltype(LockFreeQueuePoolConfig::maximumCapacity), int64_t>::value,
    "maximumCapacity type changed");
static_assert(std::is_same<decltype(LockFreeQueuePoolConfig::growThreshold), size_t>::value,
    "growThreshold type changed");
static_assert(std::is_same<decltype(LockFreeQueuePoolConfig::maximumProducers), size_t>::value,
    "maximumProducers type changed");
static_assert(std::is_same<LockFreeQueueGrowPolicy,
    std::function<size_t(const LockFreeQueueGrowContext&)>>::value, "Growth policy signature changed");
static_assert(std::is_same<LockFreeQueueShrinkPolicy,
    std::function<LockFreeQueueShrinkDecision(const LockFreeQueueShrinkContext&)>>::value,
    "Shrink policy signature changed");

static_assert(LockFreeQueueClockUnavailable == 10 && LockFreeQueueSequenceExhausted == 11,
    "Existing result values and appended sequence result must remain stable");

typedef LockFreeQueueProducer<int32_t> LockFreeQueueProducerContract;
static_assert(std::is_same<decltype(LockFreeQueuePoolConfig::producerYieldInterval), uint32_t>::value,
    "producerYieldInterval type changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::tryPushAndFence),
    LockFreeQueueResult (LockFreeQueueContractType::*)(const int32_t&, bool, bool)>::value,
    "tryPushAndFence signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::tryPushEntry),
    LockFreeQueueResult (LockFreeQueueContractType::*)(LockFreeQueueEntry<int32_t>&, bool, bool)>::value,
    "tryPushEntry signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::tryPushEntryAndFence),
    LockFreeQueueResult (LockFreeQueueContractType::*)(LockFreeQueueEntry<int32_t>&, bool, bool)>::value,
    "tryPushEntryAndFence signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::configureProducerCounters),
    LockFreeQueueResult (LockFreeQueueContractType::*)(bool)>::value,
    "configureProducerCounters signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::configureCancelableReservations),
    LockFreeQueueResult (LockFreeQueueContractType::*)(bool)>::value,
    "configureCancelableReservations signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::configureEntryOnly),
    LockFreeQueueResult (LockFreeQueueContractType::*)(bool)>::value,
    "configureEntryOnly signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::popReady),
    bool (LockFreeQueueContractType::*)(int32_t*)>::value,
    "popReady signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::popReadyBatch),
    bool (LockFreeQueueContractType::*)(int32_t*, size_t, size_t&)>::value,
    "popReadyBatch signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::popReadyPrefix),
    bool (LockFreeQueueContractType::*)(int32_t*, size_t, size_t&)>::value,
    "popReadyPrefix signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::popReadyEntryPrefix),
    bool (LockFreeQueueContractType::*)(LockFreeQueueEntry<int32_t>**, size_t, size_t&)>::value,
    "popReadyEntryPrefix signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::possiblyReady),
    bool (LockFreeQueueContractType::*)() const>::value,
    "possiblyReady signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueProducerContract::tryPushAndFence),
    LockFreeQueueResult (LockFreeQueueProducerContract::*)(const int32_t&, bool, bool)>::value,
    "Producer tryPushAndFence signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueProducerContract::tryPushEntry),
    LockFreeQueueResult (LockFreeQueueProducerContract::*)(LockFreeQueueEntry<int32_t>&, bool, bool)>::value,
    "Producer tryPushEntry signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueProducerContract::tryPushEntryAndFence),
    LockFreeQueueResult (LockFreeQueueProducerContract::*)(LockFreeQueueEntry<int32_t>&, bool, bool)>::value,
    "Producer tryPushEntryAndFence signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueContractType::tryAcquireProducer),
    LockFreeQueueResult (LockFreeQueueContractType::*)(LockFreeQueueProducerContract&, bool, bool)>::value,
    "Producer acquisition signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueProducerContract::tryPush),
    LockFreeQueueResult (LockFreeQueueProducerContract::*)(const int32_t&, bool, bool)>::value,
    "Producer tryPush signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueProducerContract::push),
    bool (LockFreeQueueProducerContract::*)(const int32_t&)>::value, "Producer push must return committed state");
static_assert(std::is_same<decltype(&LockFreeQueueProducerContract::release),
    void (LockFreeQueueProducerContract::*)()>::value, "Producer release signature changed");
static_assert(std::is_same<decltype(&LockFreeQueueProducerContract::attached),
    bool (LockFreeQueueProducerContract::*)() const>::value, "Producer attached signature changed");
static_assert(!std::is_copy_constructible<LockFreeQueueProducerContract>::value &&
    !std::is_move_constructible<LockFreeQueueProducerContract>::value, "Producer session must have one stable owner");