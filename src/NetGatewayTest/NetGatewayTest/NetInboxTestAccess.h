#pragma once
#include <stdexcept>
#include "NetSender/NetSenderAPI.h"

// 启用收件箱成员的精确签名。
struct NetInboxTestStart
{
public:
    typedef int32_t (NetSenderLocalInbox::*Type)(bool);
};

// 登记本地随机代次成员的精确签名。
struct NetInboxTestAllow
{
public:
    typedef int32_t (NetSenderLocalInbox::*Type)(const uint8_t*, int32_t, uint64_t, const uint8_t*);
};

// 撤销代次成员的精确签名。
struct NetInboxTestRemove
{
public:
    typedef void (NetSenderLocalInbox::*Type)(const uint8_t*);
};

// owner取件成员的精确签名。
struct NetInboxTestTake
{
public:
    typedef int32_t (NetSenderLocalInbox::*Type)(NetSenderLocalInput&);
};

// 故障诊断读取原收件箱状态，仅测试停止生产者后使用。
struct NetInboxTestState
{
public:
    typedef NetSenderLocalInboxState* NetSenderLocalInbox::*Type;
};

// 各测试成员的原始地址，仅由下方显式实例化登记。
template<class Tag>
struct NetInboxTestRegistry
{
public:
    /** 返回本标签唯一登记槽；首次登记前为空。
    @return 原始成员指针的测试存储引用
    */
    static typename Tag::Type& member();
};

// 通过标准显式实例化取得成员地址，生产声明和符号保持原样。
template<class Tag, typename Tag::Type Member>
struct NetInboxTestMember
{
public:
    // 非惰性登记入口；只用于测试启动期间的固定成员地址写入。
    static const typename Tag::Type m_member;
};

/** 取得已登记的正式库成员地址
@param [in] tag 选择原始成员指针类型
@return 对应成员地址；登记缺失时抛出测试失败
*/
template<class Tag> typename Tag::Type netInboxTestMember(Tag tag);

#include "NetInboxTestAccess.inl"