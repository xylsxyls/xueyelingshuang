#pragma once
#include <cstdint>
#include <vector>
#include <cstring>

/** 同模块跨类使用的局部辅助，不保存可变业务状态
*/
class NetSenderServiceGatewayHelper
{
public:
    /** 服务业务TLS仅使用系统强随机
    @param [in] context 忽略
    @param [out] output 输出
    @param [in] size 字节数
    @return 0成功，否则失败
    */
    static int32_t serviceGatewayEntropy(void* context, uint8_t* output, uint32_t size);

    /** 验证并替换可压缩的公开业务类型，失败保留原配置
    @param [in,out] destination 此实例独占的类型表
    @param [in] types 非零公开类型，空表可传空指针
    @param [in] count 类型数量
    @return NI_OK、NI_INVALID_ARGUMENT 或 NI_NO_MEMORY
    */
    static int32_t copyCompression(std::vector<uint32_t>& destination, const uint32_t* types, uint32_t count);

    /** 在主机 int32 与 ProtoMessage 数字字段的小端表示之间转换
    @param [in] value 主机数值或已取出的线路表示，两个方向使用同一转换
    @return 对应的 32 位整数位模式
    */
    static int32_t littleEndian(int32_t value);

    /** 在主机 uint64 与 ProtoMessage 数字字段的小端表示之间转换
    @param [in] value 主机数值或已取出的线路表示
    @return 对应的 64 位整数位模式
    */
    static uint64_t littleEndian(uint64_t value);

    /** 读取隧道 CLOSE 的大端有符号原因
    @param [in] bytes 已由记录解码器验证的四字节正文，可不对齐
    @return 协议中原始的 int32 原因值
    */
    static int32_t closeReason(const uint8_t* bytes);

    /** 本执行者统一单调毫秒
    @return 单调时间
    */
    static uint64_t serviceGatewayNow();

private:
    /** 生成固定小端的整数对象表示，供通用消息按其原生字节复制
    @param [in] value 32 位有符号整数或 64 位无符号整数
    @return 小端主机返回原值，大端主机返回反转字节序的值
    */
    template <typename Integer>
    static Integer integerBytes(Integer value);
};

#include "NetSenderServiceGatewayHelper.inl"