#pragma once

// 用例267，瞬时：有效业务TLS密文错投另一业务会话或管理平面必须被认证层拒绝
// 需求：外层路由字段不是TLS会话身份，业务与管理TLS密钥和交付边界必须独立
// 入口：既有NetGatewayTest指定267；预算25秒，不创建TCP端口或额外进程
// 前置：复用NetGatewayReceiveTest真实service.101证书/TLS和NetInterfaceLinkTestPair管理TLS
// 步骤：A/B各完成握手与一次往返；A第二条密文原样套B合法路由，随后套合法CONTROL外层
// 预期：B零新增业务回调且唯一NET_INTERFACE_TLS_PROTOCOL终态；管理端同错且零控制交付
// 反证：错误必须为TLS协议错误-103，不能以非法外层字段的NI_PROTOCOL_ERROR(-2)冒充
// 后置：原密文仍可在A完成往返，后继A请求继续成功；失败端不复活、不重复关闭
// 限制：业务管理运输用已认证事件替身，不覆盖真实网关进程的路由授权；管理负例经过真实管理TLS
// 清理：所有连接/身份由本用例栈拥有，通道先于借用运输析构；无文件、端口或后台线程残留
class NetTlsIsolationTest
{
public:
    /** 执行双业务会话错投和业务密文跨管理平面认证隔离
    */
    static void run();
};