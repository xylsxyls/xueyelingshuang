#pragma once
#include <stdint.h>
#include <string>
#include <vector>

/** Cook拥有的视频HTTP子进程；不开放业务或账号HTTP接口 */
class CookVideoHttp
{
public:
    /** 初始化为空的进程所有权 */
    CookVideoHttp();
    /** 仅关闭本实例创建的子进程和Job */
    ~CookVideoHttp();
    /** 启动独立视频进程，端口就绪后返回
    @param [out] message 不含播放能力的失败说明
    @return 是否已就绪，禁用时返回true
    */
    bool start(std::string& message);
    /** 正常退出及启动失败均可重复调用 */
    void stop();
    /** 检查拥有的进程是否仍存活 */
    bool alive(std::string* exitReason = nullptr) const;
    /** 在数据库授权通过后创建视频能力地址，路径不能超出资源根
    @param [in] path 已核验的完整UTF8文件路径
    @param [in] version 不可变内容版本
    @param [in] viewer 本次已核验UID，不跨用户复用
    @param [out] url 供原生video使用的有限期地址，不可记录到日志
    @param [out] message 不含能力名的错误
    @param [out] expiresIn 可空，实际剩余有效秒数
    @param [in] grant 已核验父RPC生成的元数据，缺失时拒绝
    @param [in] resource 稳定资源ID
    @param [in] refresh 是否强制新地址，旧记录仍保留至原期限
    @return 是否签发成功
    */
    static bool issue(const std::string& path, const std::string& version, const std::string& viewer,
                      std::string& url, std::string& message, int32_t* expiresIn = nullptr,
        const std::string& grant = "", const std::string& resource = "", bool refresh = false);
private:
    /** 禁止复制进程所有权 */
    CookVideoHttp(const CookVideoHttp&);
    /** 禁止赋值进程所有权 */
    CookVideoHttp& operator=(const CookVideoHttp&);
    void* m_job;
    void* m_process;
    std::string m_directory;
};
