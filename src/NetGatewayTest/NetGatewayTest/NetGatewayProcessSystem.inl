// 仅服务端测试夹具使用；原始成员地址在显式实例化时登记。
template<class Tag, typename Tag::Type Member>
const typename Tag::Type NetFixtureMember<Tag, Member>::m_value = (Tag::m_value = Member);