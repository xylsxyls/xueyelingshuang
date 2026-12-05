// 只登记精确成员地址，不修改生产访问控制或对象布局。
template<LocalDrainStateMember Member>
const LocalDrainStateMember LocalDrainRegisterMember<Member>::m_value = (LocalDrainStateSlot::m_value = Member);