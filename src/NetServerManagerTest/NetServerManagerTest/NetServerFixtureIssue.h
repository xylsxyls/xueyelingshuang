#pragma once
#include "NetInterface/NetInterfaceAPI.h"

// 使用当前构建专属的测试 CA 签发节点或服务叶身份。
class NetServerFixtureIssue
{
public:
    /** 用本次构建的独立测试根签发调用方指定的测试叶身份
    @param [in] name,request 当前叶身份名和密钥的 CSR
    @param [in] entropy,context 系统熵回调及上下文
    @param [out] certificate 验证通过的 PEM 叶证书
    @return 签发和独立测试根验证均成功时为 true
    */
    static bool issue(const std::string& name, const std::string& request,
        NetInterfaceEntropyFunction entropy, void* context, std::string& certificate);
};