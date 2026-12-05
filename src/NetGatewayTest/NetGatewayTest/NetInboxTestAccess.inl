// 仅测试持有成员地址；不增加生产字段、友元或可见入口。
template<class Tag>
typename Tag::Type& NetInboxTestRegistry<Tag>::member()
{
    static typename Tag::Type s_member = nullptr;
    return s_member;
}

template<class Tag, typename Tag::Type Member>
const typename Tag::Type NetInboxTestMember<Tag, Member>::m_member =
    (NetInboxTestRegistry<Tag>::member() = Member);

template<class Tag>
typename Tag::Type netInboxTestMember(Tag tag)
{
    (void)tag;
    if (NetInboxTestRegistry<Tag>::member() == nullptr)
    {
        throw std::runtime_error("White-box test member was not registered");
    }
    return NetInboxTestRegistry<Tag>::member();
}

template struct NetInboxTestMember<NetInboxTestStart, &NetSenderLocalInbox::start>;
template struct NetInboxTestMember<NetInboxTestAllow, &NetSenderLocalInbox::allowGeneration>;
template struct NetInboxTestMember<NetInboxTestRemove, &NetSenderLocalInbox::removeGeneration>;
template struct NetInboxTestMember<NetInboxTestTake, &NetSenderLocalInbox::take>;
template struct NetInboxTestMember<NetInboxTestState, &NetSenderLocalInbox::m_state>;