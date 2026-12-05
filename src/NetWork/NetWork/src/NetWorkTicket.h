#pragma once
#include "NetWorkClientState.h"
#include "NetWorkSenderState.h"

/** 接纳带交付票据的操作，在有效门面上登记同一次调用的诊断结果
@param [in] client 发送门面，可空
@param [in] overlaps 票据是否与借用输入重叠，重叠时保留输入
@param [out] ticket 独立存储时先清零，成功接纳后由提交器写入
@param [in] submit 当前调用内交给提交器的操作
@return 接纳结果或参数、状态、分配错误
*/
template<class Submit>
static int32_t NetWorkBeginTicket(NetWorkSenderState* client, bool overlaps, uint64_t& ticket, const Submit& submit);

#include "NetWorkTicket.inl"