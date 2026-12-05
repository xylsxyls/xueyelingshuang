template<SenderGatewayStateMember::Pointer Member>
const SenderGatewayStateMember::Pointer SenderGatewayStateAccess<Member>::m_member =
    (SenderTestMemberSlot<SenderGatewayStateMember, SenderGatewayStateMember::Pointer, 0>::value() = Member);

inline SenderGatewayStateMember::Pointer SenderTestState(SenderGatewayStateMember tag)
{
    (void)tag;
    const auto member = SenderTestMemberSlot<SenderGatewayStateMember, SenderGatewayStateMember::Pointer, 0>::value();
    if (member == nullptr)
    {
        throw std::runtime_error("Sender test member missing registration");
    }
    return member;
}