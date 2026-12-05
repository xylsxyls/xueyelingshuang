template<SenderLegacyRegistrationReceipt::StateMember Member>
const SenderLegacyRegistrationReceipt::StateMember SenderLegacyFixtureAccess<Member>::m_member =
    (SenderTestMemberSlot<SenderLegacyRegistrationReceipt, SenderLegacyRegistrationReceipt::StateMember, 0>::value() = Member);

inline SenderLegacyRegistrationReceipt::StateMember senderLegacyMember(const SenderLegacyRegistrationReceipt& tag)
{
    (void)tag;
    const auto member = SenderTestMemberSlot<SenderLegacyRegistrationReceipt, SenderLegacyRegistrationReceipt::StateMember, 0>::value();
    if (member == nullptr)
    {
        throw std::runtime_error("Sender test member missing registration");
    }
    return member;
}