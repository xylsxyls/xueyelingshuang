#pragma once
#include "NetInterface/NetInterfaceAPI.h"
#include <string>
#include <vector>

/** Cook业务的protobuf句柄拥有者，全部编解码仍调用共享NetInterface */
class CookGatewayMessage
{
  public:
    /** 创建空消息 */
    CookGatewayMessage();
    /** 擦除释放库内对象 */
    ~CookGatewayMessage();
    /** 解析有界消息
    @param [in] bytes 借用输入
    @param [in] size 长度
    @return 是否成功
    */
    bool parse(const uint8_t* bytes, uint32_t size);
    /** 读取字段
    @param [in] key 字段号
    @param [in] type 期望Variant类型
    @param [in] limit 最大字节
    @param [out] bytes 字节结果
    @param [in] optional 缺失是否允许
    @return 是否成功
    */
    bool get(uint32_t key, int32_t type, uint32_t limit, std::vector<uint8_t>& bytes, bool optional = false) const;
    /** 读取UTF8字段
    @param [in] key 字段号
    @param [out] text 结果
    @param [in] limit 最大字节
    @param [in] optional 是否可缺失
    @return 是否成功
    */
    bool string(uint32_t key, std::string& text, uint32_t limit, bool optional = false) const;
    /** 读取现有小端INT32
    @param [in] key 字段号
    @param [out] value 结果
    @return 是否成功
    */
    bool integer(uint32_t key, int32_t& value) const;
    /** 读取正UTC秒
    @param [in] key 字段号
    @param [out] value 结果
    @return 是否成功
    */
    bool time(uint32_t key, int64_t& value) const;
    /** 写字段
    @param [in] key 字段号
    @param [in] type Variant类型
    @param [in] bytes 输入
    @param [in] size 长度
    @return 是否成功
    */
    bool set(uint32_t key, int32_t type, const uint8_t* bytes, uint32_t size);
    /** 写字符串
    @param [in] key 字段号
    @param [in] text 内容
    @return 是否成功
    */
    bool setString(uint32_t key, const std::string& text);
    /** 写INT32
    @param [in] key 字段号
    @param [in] value 内容
    @return 是否成功
    */
    bool setInteger(uint32_t key, int32_t value);
    /** 序列化
    @param [out] bytes 结果
    @return 是否成功
    */
    bool encode(std::vector<uint8_t>& bytes) const;
    /** 查询同源消息状态码
    @return 状态码，非法消息返回-1
    */
    int32_t code() const;

  private:
    /** 禁止复制句柄
    @param [in] other 原对象
    */
    CookGatewayMessage(const CookGatewayMessage& other);
    /** 禁止赋值
    @param [in] other 原对象
    @return 不可调用
    */
    CookGatewayMessage& operator=(const CookGatewayMessage& other);
    // 库内句柄
    NetInterfaceMessageHandle m_handle;
    // 首次写错误
    int32_t m_error;
};