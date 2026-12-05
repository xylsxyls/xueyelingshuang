#pragma once
#include "NetClientResourceConfig.h"
#include <stdint.h>
#include <string>
#include <vector>

// 客户端网关启动参数；由进程入口填写后交给唯一任务执行者
struct NetClientGatewayConfiguration
{
public:
    // 本代运行时参数，仅在 init 期间复制，任务独占副本。
    NetClientResourceConfig m_resources;
    // 首选入口的数值IP地址，不在网络执行者中同步解析域名
    std::string m_address;
    // 发现目录缓存文件的本地路径，空字符串表示不持久化
    std::string m_cachePath;
    // 额外入口种子，与首选地址去重，数量由实际存储决定
    std::vector<NetGatewayAddress> m_seeds;
    // 显式旧链路模式用于TLS服务端身份匹配的主机名
    std::string m_hostname;
    // 显式旧链路模式使用的受信CA PEM副本
    std::string m_authority;
    // 显式旧链路模式的本地TLS证书PEM副本
    std::string m_certificate;
    // 显式旧链路模式的本地TLS私钥副本，任务析构时擦除
    std::string m_privateKey;
    // 显式旧链路模式使用的16字节设备身份，不作为账号授权
    uint8_t m_device[16];
    // 首选入口TCP端口，默认5203
    uint32_t m_port;
    // 隔离运行的最长毫秒数；0表示常驻直至StopTask
    uint32_t m_runForMs;
    // 3为透明管理网关，2为显式旧链路验证模式
    uint32_t m_protocol;

public:
    /** 对启动资源创建独立副本。协议 2 的证书和设备凭据由调用方显式提供
    @param [in] resources 本代启动使用的资源配置
    */
    explicit NetClientGatewayConfiguration(const NetClientResourceConfig& resources = NetClientResourceConfig());

    /** 擦除本实例持有的私钥；正常结束和参数校验失败均执行
    */
    ~NetClientGatewayConfiguration();

    /** 生成协议 2 的本机服务端或远端客户端 TLS 选项
    @param [in] server true 选择本机证书与私钥，false 选择远端受信根和主机名
    @return PEM 和主机名指针仅在本配置存活且字段未改变时有效
    */
    NetInterfaceTlsOptions tlsOptions(bool server) const;

    /** 解析当前网关 CLI；协议 3 可使用预设入口，协议 2 的证书和主机名须显式提供
    @param [in,out] arguments UTF8参数；Windows 将相对文件参数绑定到首次启动目录供 Guard 回放
    @param [in,out] configuration 调用前持有默认或显式资源参数，依次写入合法选项；失败时不保证回滚
    @param [in,out] stopFile 指定停止文件时写入规范路径，未指定时保留原值；通常传入空字符串
    @return 是否完整合法
    */
    static bool parseArguments(std::vector<std::string>& arguments, NetClientGatewayConfiguration& configuration,
        std::string& stopFile);

    /** 预检协议2证书/私钥配对和远端根，不初始化网络或共享缓冲区
    @return NI_OK、NI_NO_MEMORY或NI_INVALID_ARGUMENT；协议3无需TLS预检
    */
    int32_t validateTls() const;

    /** 只查询停止标记，不打开文件或跟随末级链接
    @param [in] path 已解析父目录中的绝对UTF8路径
    @return 0不存在、1普通文件、-1其他类型或查询错误
    */
    static int stopFileState(const std::string& path);

private:
    /** 核对同一父目录中两个尚不存在的叶名；已存在的目标与已确认不存在的标记互异
    @param [in] parent 已存在的父目录，含末尾分隔符
    @param [in] name 用户指定的缓存文件名或首个待建目录名
    @param [in] marker 停止标记末级名称
    @return 1 名称冲突，0 独立；-1 无法确认
    */
    static int cacheLeafConflict(const std::string& parent, const std::string& name, const std::string& marker);

    /** 验证停止文件与缓存的父目录和文件名；Windows 同目录还保留可能命中缓存临时项的 DOS 短名
    @param [in] cache,stop 现有父目录下的绝对 UTF-8 路径，停止文件已确认为不存在
    @return 两个名称可独立使用时返回 true
    */
    static bool cacheMarkerIndependent(const std::string& cache, const std::string& stop);

    /** 检查缓存文件及首个待建目录不会占用停止标记，不创建目标目录或取得进程租约
    POSIX 名称规则比较可创建并清理本次独占的临时探测目录
    @param [in] cache UTF-8 缓存路径，可包含尚未创建的父目录
    @param [in] stop 已确认不存在、其父目录存在的绝对停止标记路径
    @return 缓存路径可解析且与停止标记独立时返回 true
    */
    static bool cachePathIndependent(const std::string& cache, const std::string& stop);

#ifdef _WIN32
    /** 将相对的 CLI 路径固定在当前进程的启动目录，保留末级名称及分隔符供各文件后端校验
    @param [in,out] value 非空 UTF-8 文件路径，绝对和扩展路径保持原拼写
    @return 成功取得路径所在的工作目录时返回 true
    */
    static bool bindReplayPath(std::string& value);
#endif
};