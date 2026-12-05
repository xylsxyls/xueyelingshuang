template<class Tag, class Member, unsigned Index>
Member& SenderTestMemberSlot<Tag, Member, Index>::value()
{
    static Member s_value = nullptr;
    return s_value;
}