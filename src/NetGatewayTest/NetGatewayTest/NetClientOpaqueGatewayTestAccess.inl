// 仅测试持有成员地址；不增加生产字段、友元或可见入口。
template<class Tag>
typename Tag::Type& NetOpaqueTestRegistry<Tag>::member()
{
    static typename Tag::Type s_member = nullptr;
    return s_member;
}

template<class Tag, typename Tag::Type Member>
const typename Tag::Type NetOpaqueTestMember<Tag, Member>::m_member =
    (NetOpaqueTestRegistry<Tag>::member() = Member);

template<class Tag>
typename Tag::Type netOpaqueTestMember(Tag tag)
{
    (void)tag;
    if (NetOpaqueTestRegistry<Tag>::member() == nullptr)
    {
        throw std::runtime_error("White-box test member was not registered");
    }
    return NetOpaqueTestRegistry<Tag>::member();
}

template struct NetOpaqueTestMember<NetOpaqueTestDiscovery, &NetClientOpaqueGateway::m_discovery>;