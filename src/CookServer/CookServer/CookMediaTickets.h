#pragma once
#include <stdint.h>
#include <string>

/** 两个进程共用的有限期媒体能力协议；不拥有进程、网络或数据库 */
class CookMediaTickets
{
public:
    /** 启动阶段绑定本次私有目录，首次签发前调用
    @param [in] directory 父进程创建的资源根内独占目录
    @param [in] authorizationAvailable 本代次HTTP宿主是否安装当前授权核验器；仅为能力提示，不授予请求权限
    */
    static void init(const std::string& directory, bool authorizationAvailable = false);

    /** 由进程维护循环回收过期票据，避免签发请求承担磁盘删除。 */
    static void collectExpired();

    /** 所有签发任务收敛后清理本进程签发的描述，不删除媒体正文 */
    static void uninit();

    /** 为已通过业务授权的视频签发能力地址
    @param [in] path 资源根内完整UTF8路径
    @param [in] version 不可变版本
    @param [in] viewer 私有归属，必须与本次核验UID一致
    @param [out] url 有限期HTTP地址，不可记录到日志
    @param [out] message 失败说明
    @param [out] expiresIn 可空，剩余秒数
    @param [in] grant 已核验父RPC生成的元数据，缺失时拒绝
    @param [in] resource 稳定资源ID
    @param [in] refresh 是否强制新地址，旧记录仍保留至原期限
    @param [in] lifetimeSeconds 请求的有效秒数，0沿用完整视频配置，不能超过配置上限
    @return 是否签发成功
    */
    static bool issue(const std::string& path, const std::string& version, const std::string& viewer,
        std::string& url, std::string& message, int32_t* expiresIn = nullptr,
        const std::string& grant = "", const std::string& resource = "", bool refresh = false, int32_t lifetimeSeconds = 0);

    /** 为已生成完整音频签发能力地址
    @param [in] path 缓存文件
    @param [in] key 内容缓存标识
    @param [in] format wav或mp3
    @param [in] grant 本次已核验元数据
    @return 有限期HTTP地址，失败为空
    */
    static std::string audioUrl(const std::string& path, const std::string& key, const std::string& format, const std::string& grant = "");

    /** 为授权图片签发本地读取能力，不经过业务进程传输正文
    @param [in] path 资源根内UTF8文件路径
    @param [in] version 不可变内容版本
    @param [in] format jpg或png
    @param [in] grant 当前请求核验元数据
    @param [in] resource 稳定业务资源标识
    @param [out] url 有限期HTTP地址
    @param [out] message 失败说明
    @param [out] expiresIn 剩余有效秒数
    @return 是否签发成功
    */
    static bool issueImage(const std::string& path, const std::string& version, const std::string& format,
        const std::string& grant, const std::string& resource, std::string& url, std::string& message, int32_t& expiresIn);

private:
    /** 共用的视频、图片和音频描述协议，正文始终由HTTP进程从本地读取
    @param [in] source 已授权资源路径
    @param [in] version 内容版本
    @param [in] viewer 私有归属
    @param [in] audioFormat 空为视频，否则wav、mp3、jpg或png
    @param [out] url 能力地址
    @param [out] message 失败说明
    @param [out] expiresIn 可空，剩余秒数
    @param [in] grant 已核验父RPC生成的元数据，缺失时拒绝
    @param [in] resource 稳定资源ID
    @param [in] refresh 是否强制新地址，旧记录仍保留至原期限
    @param [in] lifetimeSeconds 请求有效秒数，0沿用完整视频配置
    @return 是否签发成功
    */
    static bool issueMedia(const std::string& source, const std::string& version, const std::string& viewer,
        const std::string& audioFormat, std::string& url, std::string& message, int32_t* expiresIn,
        const std::string& grant, const std::string& resource, bool refresh, int32_t lifetimeSeconds);
};
