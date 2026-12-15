#pragma once

#include <stdint.h>

/** 调用方拥有的外部载荷；成功入队后保持地址和字段不变，直到消费返回或静止 destroy
*/
template <class T>
#if defined(_MSC_VER)
struct __declspec(align(8)) LockFreeQueueEntry
#else
struct alignas(alignof(T) > 8 ? alignof(T) : 8) LockFreeQueueEntry
#endif
{
public:
    // 调用方构造和析构；值输出接口复制临时对象，地址输出接口不访问 T；队列不移动或析构本值
    T m_value;
    // 队列独占的归还额度标识。EntryOnly 成功路径不读写它，队外不得按当前额度解释
    uint64_t m_cookie;
    // 队列独占的额度所属块，固定 EntryOnly 直接使用唯一块，其他模式读取此字段
    void* m_owner;

public:
    /** 创建未入队的外部载荷；复制构造异常由创建者处理
    @param [in] value 初始载荷
    */
    explicit LockFreeQueueEntry(const T& value = T());

    /** 禁止复制，避免误复制处于队列内的额度身份
    @param [in] other 不允许复制的源对象
    */
    LockFreeQueueEntry(const LockFreeQueueEntry& other) = delete;

    /** 禁止赋值，载荷修改只允许在未入队或消费已经返回时进行
    @param [in] other 不允许复制的源对象
    @return 不可调用；此赋值操作已禁用
    */
    LockFreeQueueEntry& operator=(const LockFreeQueueEntry& other) = delete;

};

#include "LockFreeQueueEntry.inl"