#pragma once
#include "AccountTypes.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <string>
#include <vector>

// Account内部的同源protobuf薄封装，所有分配/释放留在NetInterface模块。
class AccountWire
{
  public:
    /** 创建消息，失败记录NI错误
    */
    AccountWire();

    /** 在所属模块释放消息
    */
    ~AccountWire();

    /** 解析并清除旧消息
    @param [in] data 完整消息
    @param [in] size 最多8192字节
    @return 是否成功
    */
    bool parse(const uint8_t* data, uint32_t size);

    /** 读取严格字符串字段，拒绝内嵌NUL和错误类型
    @param [in] field 字段号
    @param [out] value 字符串
    @param [in] limit 字节上限
    @param [in] optional 是否允许缺失
    @return 是否符合契约
    */
    bool readString(int32_t field, std::string& value, uint32_t limit, bool optional = false);

    /** 读取INT32；UINT64等不能暗转换
    @param [in] field 字段
    @param [out] value 数值
    @return 是否成功
    */
    bool readInt(int32_t field, int32_t& value);

    /** 读取UINT64，时间要求在有符号64位范围
    @param [in] field 字段
    @param [out] value 数值
    @return 是否成功
    */
    bool readTime(int32_t field, int64_t& value);

    /** 写字符串
    @param [in] field 字段
    @param [in] value UTF8字节
    */
    void writeString(int32_t field, const std::string& value);

    /** 写固定INT32的小端字节
    @param [in] field 字段
    @param [in] value 数值
    */
    void writeInt(int32_t field, int32_t value);

    /** 写非负时间为UINT64小端字节
    @param [in] field 字段
    @param [in] value 时间秒
    */
    void writeTime(int32_t field, int64_t value);

    /** 写同义业务码及固定文本
    @param [in] result AccountResult
    */
    void writeResult(int32_t result);

    /** 序列化至本模块拥有缓冲
    @param [out] output 编码结果，失败清空
    @return 是否成功
    */
    bool encode(std::vector<uint8_t>& output);

    /** 原protobuf状态码，读取失败为INVALID
    @return 业务码
    */
    int32_t result();

    /** 校验结果字段及顶层code一致性，区分合法INVALID拒绝和损坏响应
    @param [out] result 成功时返回业务结果，失败置ACCOUNT_INVALID
    @return 结果协议是否有效
    */
    bool readResult(int32_t& result);

  private:
    /** 禁止复制模块句柄
    @param [in] other 原实例
    */
    AccountWire(const AccountWire& other);

    /** 禁止赋值
    @param [in] other 原实例
    @return 不可调用
    */
    AccountWire& operator=(const AccountWire& other);

  private:
    NetInterfaceMessageHandle m_message;
    int32_t m_error;
};