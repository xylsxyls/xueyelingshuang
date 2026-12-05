// 本源文件在快照观察槽声明后包含，显式实例化完成静态登记。
template<ClientSnapshotMember Member>
const ClientSnapshotMember ClientRegisterSnapshot<Member>::m_value = (g_clientSnapshot = Member);