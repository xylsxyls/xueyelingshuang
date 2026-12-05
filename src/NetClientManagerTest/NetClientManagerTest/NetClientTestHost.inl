// 只在本测试宿主中实例化，所有真实池成员仍由生产网关拥有。
template<class Pool>
typename ClientPoolAccess<Pool>::Type ClientPoolAccess<Pool>::m_member = nullptr;

template<class Pool, Pool NetClientGateway::*Member>
const typename ClientPoolAccess<Pool>::Type ClientTestPoolMember<Pool, Member>::m_value =
    (ClientPoolAccess<Pool>::m_member = Member);

/** 将配置对应的真实对象池填满，归还一个槽后再次借用
@param [in,out] pool 网关拥有的对象池
@param [in] count,args 实际物理上限与构造参数
@return 只在超额分配被拒且归还能复用时返回 true
*/
template<class T, class... Args>
static bool ClientCheckPool(NetObjectPool<T>& pool, size_t count, const Args&... args)
{
    std::vector<NetObjectReference<T>> records(count);
    for (auto& record : records)
    {
        if (pool.create(record, args...) != NI_OK)
        {
            return false;
        }
    }
    NetObjectReference<T> extra;
    if (pool.create(extra, args...) != NI_LIMIT_EXCEEDED || extra)
    {
        return false;
    }
    records.front().reset();
    return pool.create(extra, args...) == NI_OK && extra.get() != nullptr;
}