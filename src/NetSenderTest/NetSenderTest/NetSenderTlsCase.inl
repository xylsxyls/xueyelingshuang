template<NetSenderLocalState* NetSenderLocal::*Local, NetSenderLocalInboxState* NetSenderLocalInbox::*Inbox>
const bool SenderTlsIdentityAccess<Local, Inbox>::m_registered =
    (SenderTestMemberSlot<SenderTlsIdentityTag, NetSenderLocalState* NetSenderLocal::*, 0>::value() = Local,
     SenderTestMemberSlot<SenderTlsIdentityTag, NetSenderLocalInboxState* NetSenderLocalInbox::*, 1>::value() = Inbox, true);

inline const NetSenderLocalState& SenderTestTlsState(const NetSenderLocal& local)
{
    const auto member = SenderTestMemberSlot<SenderTlsIdentityTag, NetSenderLocalState* NetSenderLocal::*, 0>::value();
    if (member == nullptr)
    {
        throw std::runtime_error("Sender TLS state missing registration");
    }
    return *(local.*member);
}

inline NetSenderLocalInboxState& SenderTestTlsInbox(NetSenderLocalInbox& inbox)
{
    const auto member = SenderTestMemberSlot<SenderTlsIdentityTag, NetSenderLocalInboxState* NetSenderLocalInbox::*, 1>::value();
    if (member == nullptr)
    {
        throw std::runtime_error("Sender inbox missing registration");
    }
    return *(inbox.*member);
}