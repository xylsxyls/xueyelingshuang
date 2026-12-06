#pragma once
#include "NetInterface/NetInterfaceAPI.h"
#include <string>
#include <vector>

// 测试输入/断言通过正式NI消息ABI，账号业务仍由Account实现
class AccountTestMessage
{
public:
    /** 创建本模块拥有的消息
    */
    AccountTestMessage();

    /** 回创建模块释放
    */
    ~AccountTestMessage();

    /** 解析完整消息，不沿用旧字段
    @param [in] bytes 正文，最多8192字节
    @return 正式解析成功
    */
    bool parse(const std::vector<uint8_t>& bytes);

    /** 写字符串参数
    @param [in] key 协议字段
    @param [in] value UTF8内容
    @return NI接纳
    */
    bool text(int32_t key, const std::string& value);

    /** 写小端INT32字段
    @param [in] key 协议字段
    @param [in] value 整数
    @return NI接纳
    */
    bool number(int32_t key, int32_t value);

    /** 读严格STRING字段
    @param [in] key 字段
    @return 完整字符串，失败清空且good为false
    */
    std::string text(int32_t key);

    /** 读严格INT32字段
    @param [in] key 字段
    @return 整数，失败good为false
    */
    int32_t number(int32_t key);

    /** 读严格UINT64字段
    @param [in] key 字段
    @return 完整数值，失败good为false
    */
    uint64_t time(int32_t key);

    /** 编码测试输入
    @return 完整字节，失败返回空且good为false
    */
    std::vector<uint8_t> encode();

    /** 当前累计操作是否成功
    @return 首个错误未发生
    */
    bool good() const;

private:
    /** 严格读取协议字段
    @param [in] key 字段
    @param [in] type 真实Variant类型
    @param [in] maximum 字节上限
    @return 复制内容，失败清空
    */
    std::vector<uint8_t> field(int32_t key, int32_t type, uint32_t maximum);

private:
    NetInterfaceMessageHandle m_message;
    bool m_good;
};