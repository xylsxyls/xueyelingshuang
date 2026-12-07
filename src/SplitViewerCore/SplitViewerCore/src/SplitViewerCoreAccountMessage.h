#pragma once
#include "SplitViewerCoreAccountSdk.h"
#include <string>
#include <vector>

/** 同源protobuf C接口的本模块所有权适配，不自行实现账户协议。 */
class SplitViewerCoreAccountMessage
{
public:
    /** 在SDK内创建消息，失败时保持空句柄。 */
    SplitViewerCoreAccountMessage();
    /** 在创建模块释放消息。 */
    ~SplitViewerCoreAccountMessage();
    /** 解析有限账户体。
    @param [in] bytes 借用数据
    @param [in] size 最多8192字节
    @return 同源SDK是否接纳
    */
    bool parse(const uint8_t* bytes, uint32_t size);
    /** 设置UTF8字段。
    @param [in] field Account已有字段号
    @param [in] value 输入文本
    @return 是否成功
    */
    bool text(uint32_t field, const std::string& value);
    /** 设置有符号答案等INT32参数。
    @param [in] field 已有字段号
    @param [in] value 输入值
    @return 是否成功
    */
    bool number(uint32_t field, int32_t value);
    /** 读取UTF8显示字段，非法或缺少返回空串。
    @param [in] field 已有字段号
    @return 本模块复制的文本
    */
    std::string text(uint32_t field) const;
    /** 读取INT32/INT64数字，非法或缺少返回0。
    @param [in] field 已有字段号
    @return 字段值
    */
    int64_t number(uint32_t field) const;
    /** 通过SDK编码，失败不返回半包。
    @param [out] bytes 本模块持有的字节
    @return 是否成功
    */
    bool encode(std::vector<uint8_t>& bytes) const;
private:
    // SDK拥有，只在单执行者使用。
    NetInterfaceMessageHandle m_message;
    /** 禁止复制拥有的SDK句柄。 */
    SplitViewerCoreAccountMessage(const SplitViewerCoreAccountMessage&);
    /** 禁止赋值拥有的SDK句柄。 */
    SplitViewerCoreAccountMessage& operator=(const SplitViewerCoreAccountMessage&);
};