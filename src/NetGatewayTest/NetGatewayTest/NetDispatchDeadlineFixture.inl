// 仅测试持有成员地址，生产代码中不增加访问入口
template<class Tag>
typename Tag::Type& NetDispatchDeadlineSlot<Tag>::value()
{
    static typename Tag::Type s_member = nullptr;
    return s_member;
}

template<class Tag, typename Tag::Type Member>
const typename Tag::Type NetDispatchDeadlineBind<Tag, Member>::m_member = (NetDispatchDeadlineSlot<Tag>::value() = Member);

template<class Tag>
typename Tag::Type netDispatchDeadlineState(Tag tag)
{
    (void)tag;
    if (NetDispatchDeadlineSlot<Tag>::value() == nullptr)
    {
        throw std::runtime_error("White-box test member was not registered");
    }
    return NetDispatchDeadlineSlot<Tag>::value();
}