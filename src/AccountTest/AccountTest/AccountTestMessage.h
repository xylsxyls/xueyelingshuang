#pragma once
#include "NetInterface/NetInterfaceAPI.h"
#include <string>
#include <vector>

/** 通过公开消息ABI独立构造服务响应，不调用Account的私有编解码器 */
class AccountTestMessage
{
public:

    /** 创建测试拥有的消息 */
    AccountTestMessage();

    /** 释放到原创建模块 */
    ~AccountTestMessage();

    /** 解析完整响应
    @param [in] data 借用正文
    @param [in] size 字节数
    @return 解析成功
    */
    bool parse(const uint8_t* data, uint32_t size);

    /** 写UTF8字符串字段
    @param [in] field 字段号
    @param [in] value 内容
    */
    void writeString(int32_t field, const std::string& value);

    /** 写小端INT32字段
    @param [in] field 字段号
    @param [in] value 内容
    */
    void writeInt(int32_t field, int32_t value);

    /** 写小端UINT64时间
    @param [in] field 字段号
    @param [in] value 非负秒数
    */
    void writeTime(int32_t field, int64_t value);

    /** 写相同的顶层业务码和结果字段
    @param [in] result 业务码
    */
    void writeResult(int32_t result);

    /** 精确读取字符串；测试预期由用例独立核验
    @param [in] field 字段号
    @param [out] value 成功时替换
    @param [in] maximum 上限
    @return 类型及大小正确
    */
    bool readString(int32_t field, std::string& value, uint32_t maximum);

    /** 精确读取INT32
    @param [in] field 字段号
    @param [out] value 成功时写入
    @return 类型及大小正确
    */
    bool readInt(int32_t field, int32_t& value);

    /** 编码当前测试消息
    @param [out] output 成功时完整正文
    @return 之前写入及本次编码均成功
    */
    bool encode(std::vector<uint8_t>& output);
private:

    /** 禁止复制拥有的句柄
    @param [in] other 原实例
    */
    AccountTestMessage(const AccountTestMessage& other);

    /** 禁止复制拥有的句柄
    @param [in] other 原实例
    @return 不可调用
    */
    AccountTestMessage& operator=(const AccountTestMessage& other);
    // 本模块创建和释放的消息句柄。
    NetInterfaceMessageHandle m_message;
    // 累计记录字段写入是否成功。
    bool m_good;
};