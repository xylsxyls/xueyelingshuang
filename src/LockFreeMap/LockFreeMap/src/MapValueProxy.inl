#ifndef LOCK_FREE_MAP_VALUE_PROXY_INL
#define LOCK_FREE_MAP_VALUE_PROXY_INL

template <typename KeyType, typename ValueType, typename LessType, size_t MaxLevel>
MapValueProxy<KeyType, ValueType, LessType, MaxLevel>::MapValueProxy(LockFreeMap<KeyType, ValueType, LessType, MaxLevel>* map, const KeyType& key) :
m_map(map),
m_key(key)
{

}

template <typename KeyType, typename ValueType, typename LessType, size_t MaxLevel>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
MapValueProxy<KeyType, ValueType, LessType, MaxLevel>& MapValueProxy<KeyType, ValueType, LessType, MaxLevel>::operator=(const ValueType& value)
{
    if (m_map == nullptr)
    {
        throw LockFreeMapError(LOCK_FREE_MAP_INVALID);
    }
    const LockFreeMapStatus status = m_map->lockFreeMapSet(m_key, value);
    if (status != LOCK_FREE_MAP_COMMITTED)
    {
        throw LockFreeMapError(status);
    }
    return *this;
}

template <typename KeyType, typename ValueType, typename LessType, size_t MaxLevel>
MapValueProxy<KeyType, ValueType, LessType, MaxLevel>& MapValueProxy<KeyType, ValueType, LessType, MaxLevel>::operator=(const MapValueProxy& other)
{
    if (this == &other)
    {
        return *this;
    }
    if (m_map == nullptr || other.m_map == nullptr)
    {
        throw LockFreeMapError(LOCK_FREE_MAP_INVALID);
    }
    LockFreeMapStatus status;
    try
    {
        // 即使命中也需先准备接收值，默认构造异常与用户复制异常使用相同的错误合同。
        ValueType otherValue{};
        /** 在源值的保护范围内复制一次，代理不需要创建版本凭据
        @param [in] source 仅供本次赋值读取的值
        */
        status = other.m_map->lockFreeMapVisit(other.m_key, [&otherValue](const ValueType& source)
        {
            otherValue = source;
        });
        if (status == LOCK_FREE_MAP_OK || status == LOCK_FREE_MAP_NOT_FOUND)
        {
            status = m_map->lockFreeMapSet(m_key, otherValue);
        }
    }
    catch (...)
    {
        status = LOCK_FREE_MAP_USER_EXCEPTION;
    }
    if (status != LOCK_FREE_MAP_COMMITTED)
    {
        throw LockFreeMapError(status);
    }
    return *this;
}

template <typename KeyType, typename ValueType, typename LessType, size_t MaxLevel>
MapValueProxy<KeyType, ValueType, LessType, MaxLevel>::operator ValueType() const
{
    return value(ValueType());
}

template <typename KeyType, typename ValueType, typename LessType, size_t MaxLevel>
bool MapValueProxy<KeyType, ValueType, LessType, MaxLevel>::get(ValueType& value) const
{
    if (m_map == nullptr)
    {
        return false;
    }
    return m_map->get(m_key, value);
}

template <typename KeyType, typename ValueType, typename LessType, size_t MaxLevel>
ValueType MapValueProxy<KeyType, ValueType, LessType, MaxLevel>::value(const ValueType& defaultValue) const
{
    ValueType result = defaultValue;
    if (m_map != nullptr)
    {
        m_map->get(m_key, result);
    }
    return result;
}

#endif // LOCK_FREE_MAP_VALUE_PROXY_INL