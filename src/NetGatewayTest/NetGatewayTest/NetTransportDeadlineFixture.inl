// 仅测试持有成员地址，生产代码中不增加访问入口
template<class Tag>
typename Tag::Type& NetTransportDeadlineSlot<Tag>::value()
{
    static typename Tag::Type s_member = nullptr;
    return s_member;
}

template<class Tag, typename Tag::Type Member>
const typename Tag::Type NetTransportDeadlineBind<Tag, Member>::m_member = (NetTransportDeadlineSlot<Tag>::value() = Member);

template<class Tag>
typename Tag::Type netTransportDeadlineMember(Tag tag)
{
    (void)tag;
    if (NetTransportDeadlineSlot<Tag>::value() == nullptr)
    {
        throw std::runtime_error("White-box test member was not registered");
    }
    return NetTransportDeadlineSlot<Tag>::value();
}