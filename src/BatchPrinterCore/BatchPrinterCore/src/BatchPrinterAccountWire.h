#pragma once
#define ACCOUNT_USE_C
#include "Account/AccountAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <string>
#include <vector>

/** Account消息的RAII适配，只调用既有同源protobuf C++接口
*/
class BatchPrinterAccountWire
{
public:
    /** 建立空消息，分配失败通过good返回false
    */
    BatchPrinterAccountWire();
    /** 在分配模块释放消息
    */
    ~BatchPrinterAccountWire();
    /** 是否成功创建消息
    */
    bool good() const;
    /** 解析一份借用消息，失败不沿用旧字段
    */
    bool parse(const uint8_t* bytes, uint32_t size);
    /** 设置UTF8字段；不输出文本到日志
    */
    bool text(uint32_t field, const std::string& value);
    /** 读取UTF8字段，缺失返回空串
    */
    std::string text(uint32_t field) const;
    /** 设置协议int32字段，沿用NetInterface规定的小端编码
    */
    bool number(uint32_t field, int32_t value);
    /** 读取非负4/8字节数值，缺失/类型不匹配返回0
    */
    uint64_t number(uint32_t field) const;
    /** 编码不超过Account既有8192字节上限的消息
    */
    bool encode(std::vector<uint8_t>& bytes) const;

private:
    BatchPrinterAccountWire(const BatchPrinterAccountWire&);
    BatchPrinterAccountWire& operator=(const BatchPrinterAccountWire&);
    // NetInterface分配模块拥有的消息句柄，析构通过原模块释放
    NetInterfaceMessageHandle m_message;
};