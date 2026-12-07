#pragma once
#include "CookGatewayModels.h"

/** 只使用NetInterface公开protobuf接口构造Cook业务载荷 */
class CookGatewayWire
{
  public:
    /** 提取有界认证体；业务大体不能传到AccountServer
    @param [in] call 根请求
    @param [in] operation 实际Account命令
    @param [in] product 本服务产品号
    @param [out] output 不含Cook业务大字段的认证体
    @return NI_OK或负数
    */
    static int32_t authentication(const CookGatewayCall& call, uint32_t operation, uint32_t product, std::vector<uint8_t>& output);

    /** 校验AccountServer业务码及成功身份，不信客户端VIP字段
    @param [in] bytes AccountServer响应
    @param [in] size 长度
    @param [in] product 本产品
    @param [out] identity 成功才填入身份，否则非法用户
    @return AccountResult
    */
    static int32_t identity(const uint8_t* bytes, uint32_t size, uint32_t product, CookGatewayIdentity& identity);

    /** 将有界Cook请求转换成既有业务路由对象，不发起HTTP网络
    @param [in] call 根请求
    @param [out] request 仅GET/POST和相对api路径
    @return NI_OK或负数
    */
    static int32_t request(const CookGatewayCall& call, HttpRequest& request);

    /** 封装原业务响应与本次账户证明，不返回服务端路径
    @param [in] response 原业务结果
    @param [in] proof AccountServer响应，可空
    @param [out] output protobuf结果
    @return NI_OK或负数
    */
    static int32_t response(const HttpResponse& response, const std::vector<uint8_t>& proof, std::vector<uint8_t>& output);

    /** 读取注册昵称，缺失为空
    @param [in] call 注册根请求
    @return 昵称
    */
    static std::string nickname(const CookGatewayCall& call);

    /** 编码NRP2信封；frame由调用者填写种类/路由号/类型
    @param [in,out] frame 仅REQUEST/RESPONSE
    @param [in] value 剩余期限或传输状态
    @param [in] parent 子请求父号
    @param [in] data 业务体
    @param [out] wire 拥有信封及数据
    @return NI_OK或负数
    */
    static int32_t rpc(NetInterfaceFrame& frame, uint32_t value, uint64_t parent, const std::vector<uint8_t>& data,
                       std::vector<uint8_t>& wire);

  private:
    /** 严格还原Cook查询参数，不接纳嵌入零字节或重复键
    @param [in] input 编码片段
    @param [out] output UTF8字节
    @return 合法编码
    */
    static bool decodeQuery(const std::string& input, std::string& output);
};