// 仅测试持有成员地址，生产代码中不增加访问入口
template<class Tag>
typename Tag::Type& NetCloseClockSlot<Tag>::value()
{
    static typename Tag::Type s_member = nullptr;
    return s_member;
}

template<class Tag, typename Tag::Type Member>
const typename Tag::Type NetCloseClockMember<Tag, Member>::m_member = (NetCloseClockSlot<Tag>::value() = Member);

template<class Tag>
typename Tag::Type netCloseClockState(Tag tag)
{
    (void)tag;
    if (NetCloseClockSlot<Tag>::value() == nullptr)
    {
        throw std::runtime_error("White-box test member was not registered");
    }
    return NetCloseClockSlot<Tag>::value();
}