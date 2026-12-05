#pragma once
#include <stdexcept>

// 测试侧独立定位槽，不修改生产声明或对象布局
template<class Tag, class Member, unsigned Index>
class SenderTestMemberSlot
{
public:
    /** 返回指定测试标签的成员地址槽
    @return 显式登记前为空的成员指针引用
    */
    static Member& value();
};

#include "NetSenderTestMembers.inl"