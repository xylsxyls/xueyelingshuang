#ifndef LOCK_FREE_QUEUE_POLICY_INL
#define LOCK_FREE_QUEUE_POLICY_INL

inline LockFreeQueuePoolConfig::LockFreeQueuePoolConfig() :
initialCapacity(64),
growThreshold(0),
maximumCapacity(-1),
maximumProducers(1024),
producerYieldInterval(4096)
{

}

inline LockFreeQueueError::LockFreeQueueError(LockFreeQueueResult result) :
m_result(result)
{

}

inline LockFreeQueueResult LockFreeQueueError::status() const
{
    return m_result;
}

inline const char* LockFreeQueueError::what() const throw()
{
    switch (m_result)
    {
    case LockFreeQueueSuccess:
    {
        return "LockFreeQueue: success";
    }
    case LockFreeQueueCapacityLimit:
    {
        return "LockFreeQueue: node or metadata capacity exhausted";
    }
    case LockFreeQueueAllocationFailure:
    {
        return "LockFreeQueue: allocation failed";
    }
    case LockFreeQueueConstructionFailure:
    {
        return "LockFreeQueue: payload construction failed";
    }
    case LockFreeQueueNotInitialized:
    {
        return "LockFreeQueue: not initialized";
    }
    case LockFreeQueueBusy:
    {
        return "LockFreeQueue: try operation lost contention";
    }
    case LockFreeQueueResourceUnavailable:
    {
        return "LockFreeQueue: storage cannot be reused yet or capacity waiting is unavailable";
    }
    case LockFreeQueueInvalidState:
    {
        return "LockFreeQueue: operation is invalid in the current state";
    }
    case LockFreeQueueGrowthDeclined:
    {
        return "LockFreeQueue: growth declined";
    }
    case LockFreeQueuePolicyFailure:
    {
        return "LockFreeQueue: policy failed";
    }
    case LockFreeQueueInvalidConfiguration:
    {
        return "LockFreeQueue: invalid configuration";
    }
    case LockFreeQueueAtomicUnavailable:
    {
        return "LockFreeQueue: required atomics are not lock-free";
    }
    case LockFreeQueueClockUnavailable:
    {
        return "LockFreeQueue: monotonic clock unavailable";
    }
    case LockFreeQueueSequenceExhausted:
    {
        return "LockFreeQueue: structural sequence exhausted; quiescent reset required";
    }
    default:
    {
        return "LockFreeQueue: unknown result";
    }
    }
}

#endif