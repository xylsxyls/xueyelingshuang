#pragma once
#include "SplitViewerCoreMacro.h"
#include <stdint.h>
#include <string>

/** 单实例网关接入配置，不包含账户规则或实际socket；宿主在init前定制并保持借用context有效
*/
struct SplitViewerCoreAPI SplitViewerCoreGatewayConfig
{
public:
    // 非零公开产品号，默认SplitViewer的102；内部0不属于客户端目标
    uint32_t m_productId;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4251)
#endif
    // 产品安装作用域持久化的非零16字节标识，32个小写十六进制字符
    std::string m_deviceHex;
#ifdef _MSC_VER
#pragma warning(pop)
#pragma warning(push)
#pragma warning(disable : 4251)
#endif
    // 原生进程内提供方的数值IPv4/IPv6地址，桌面IPC不使用
    std::string m_serverAddress;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    // 0发现正常网关；正数仅桌面后端固定诊断，不能传给共同ConnectService
    int32_t m_gatewayPid;
    // 原生进程内远端端口，1至65535
    uint32_t m_serverPort;
    // 协商在途请求数，1至128
    uint32_t m_maxRequests;
    // 协商单块字节数，1024至65536，不是外层窗口大小
    uint32_t m_maxChunk;
    // TLS与应用握手期限，100至60000毫秒
    uint32_t m_handshakeTimeoutMs;
    // 单请求原总期限，1至60000毫秒，包含接纳后的排队
    uint32_t m_requestTimeoutMs;
    // 桌面接收器旧映射暂未释放时的创建总预算，1至60000毫秒
    uint32_t m_prepareTimeoutMs;
    // 临时创建失败后的重试间隔，1至准备总预算，毫秒
    uint32_t m_prepareRetryMs;
    // 最终非GUI兜底收敛预算，1至60000毫秒；默认6000覆盖SDK最多五秒尾包排空
    // 正常关闭应先显式close/poll/uninit，预算耗尽不等于已释放
    uint32_t m_closeTimeoutMs;
    // 桌面1、原生手机2、微信3；传输选择不决定设备类别
    uint32_t m_platform;
    // 原生进程内入口登记网络/强随机宿主的函数，返回NI_OK才允许创建实例
    int32_t (*m_prepareHost)(void* context);
    // 借用至全部实例实际释放；函数必须幂等，不创建业务窗口
    void* m_hostContext;

public:
    /** 初始化安全预算，不读取环境或获取业务资源
    */
    SplitViewerCoreGatewayConfig();

    /** 校验本产品配置，不授予网络或账户资格
    @return 字段符合当前提供方契约时为true
    */
    bool isValid() const;

    /** 校验产品持久设备标识的正式文本形式
    @param [in] value 32个小写十六进制字符，不能全零
    @return 满足设备标识契约为true
    */
    static bool isDeviceValid(const std::string& value);
};