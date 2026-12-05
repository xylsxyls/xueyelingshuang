// 由本源文件在观察槽声明后包含；显式实例化静态登记真实成员。
template<ClientDialMember Member>
const ClientDialMember ClientRegisterDial<Member>::m_value = (g_clientDial = Member);

template<ClientOptionsMember Member>
const ClientOptionsMember ClientRegisterOptions<Member>::m_value = (g_clientOptions = Member);