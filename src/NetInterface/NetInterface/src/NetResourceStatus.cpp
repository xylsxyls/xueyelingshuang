#include "NetResourceStatus.h"

int32_t NetResourceStatus::queue(LockFreeQueueResult result)
{
    switch (result)
    {
    case LockFreeQueueSuccess:
        return NI_OK;
    case LockFreeQueueCapacityLimit:
    case LockFreeQueueGrowthDeclined:
    case LockFreeQueueSequenceExhausted:
    case LockFreeQueueResourceUnavailable:
        return NI_LIMIT_EXCEEDED;
    case LockFreeQueueAllocationFailure:
        return NI_NO_MEMORY;
    case LockFreeQueueInvalidConfiguration:
        return NI_INVALID_ARGUMENT;
    case LockFreeQueueAtomicUnavailable:
        return NI_NOT_SUPPORTED;
    default:
        return NI_INVALID_STATE;
    }
}

int32_t NetResourceStatus::index(LockFreeHashMapStatus status)
{
    switch (status)
    {
    case LockFreeHashMapOk: return NI_OK;
    case LockFreeHashMapCapacityLimit:
    case LockFreeHashMapGrowthDeclined:
    case LockFreeHashMapProtectionUnavailable:
    case LockFreeHashMapVersionExhausted:
    case LockFreeHashMapDirectoryFull:
        return NI_LIMIT_EXCEEDED;
    case LockFreeHashMapNoMemory:
        return NI_NO_MEMORY;
    case LockFreeHashMapNotFound:
        return NI_NOT_FOUND;
    case LockFreeHashMapInvalidArgument:
        return NI_INVALID_ARGUMENT;
    case LockFreeHashMapUnsupported:
        return NI_NOT_SUPPORTED;
    default:
        return NI_INVALID_STATE;
    }
}