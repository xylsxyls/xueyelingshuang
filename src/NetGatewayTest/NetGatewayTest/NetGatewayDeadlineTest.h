#pragma once

struct NetInterfaceTlsOptions;
/** 借用现有测试TLS证书和强随机配置，供隔离源码TU使用
@param [in] server 是否服务端
@param [in] hostname 客户端验证域名
@return 当前测试专用配置
*/
NetInterfaceTlsOptions netGatewayDeadlineTlsOptions(bool server, const char* hostname);

// 内层真实TLS前缀在固定排空期限内才能交付，覆盖回调跨界。
class NetGatewayDeadlineTest
{
public:
    /** 验证onReady和首帧回调跨界后不会交付到期后的下一帧
    */
    static void run();
};