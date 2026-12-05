template<class Tag>
typename Tag::Type& NetManagedBudgetRegistry<Tag>::member()
{
    static typename Tag::Type s_member = nullptr;
    return s_member;
}
template<class Tag, typename Tag::Type Member>
const typename Tag::Type NetManagedBudgetMember<Tag, Member>::m_member =
    (NetManagedBudgetRegistry<Tag>::member() = Member);
template<class Tag>
typename Tag::Type netManagedBudgetMember(Tag tag)
{
    (void)tag;
    if (NetManagedBudgetRegistry<Tag>::member() == nullptr)
    {
        throw std::runtime_error("managed deadline member missing");
    }
    return NetManagedBudgetRegistry<Tag>::member();
}
template struct NetManagedBudgetMember<NetManagedBudgetRouter, &NetBudgetManaged::m_router>;
template struct NetManagedBudgetMember<NetManagedBudgetHandler, &NetBudgetManaged::m_handler>;
template struct NetManagedBudgetMember<NetManagedBudgetPeer, &NetBudgetManaged::addPeer>;
template struct NetManagedBudgetMember<NetManagedBudgetInbound, &NetBudgetManaged::onGatewayClientFrame>;
template struct NetManagedBudgetMember<NetManagedBudgetQueue, &NetBudgetManaged::m_queue>;
template struct NetManagedBudgetMember<NetManagedBudgetListener, &NetBudgetManaged::m_listener>;
template struct NetManagedBudgetMember<NetManagedBudgetProduct, &NetBudgetManaged::m_product>;
template struct NetManagedBudgetMember<NetManagedBudgetEndpoint, &NetBudgetManaged::m_internalEndpoint>;
template struct NetManagedBudgetMember<NetManagedBudgetChannel, &NetBudgetManaged::m_internalChannel>;
template struct NetManagedBudgetMember<NetManagedBudgetPump, &NetBudgetManaged::pumpQueue>;
template struct NetManagedBudgetMember<NetManagedBudgetReady, &NetBudgetManaged::onReady>;

template struct NetManagedBudgetMember<NetManagedBudgetInternalPump, &NetBudgetManaged::pumpInternal>;

template struct NetManagedBudgetMember<NetManagedBudgetGeneration, &NetBudgetManaged::m_generation>;

template struct NetManagedBudgetMember<NetManagedBudgetLimit, &NetBudgetManaged::m_limit>;

template struct NetManagedBudgetMember<NetManagedBudgetHandshake, &NetBudgetManaged::m_internalHandshake>;

template struct NetManagedBudgetMember<NetManagedBudgetClosing, &NetBudgetManaged::m_internalClosing>;
template struct NetManagedBudgetMember<NetManagedBudgetFrame, &NetBudgetManaged::onFrame>;