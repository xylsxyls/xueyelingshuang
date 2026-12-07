#pragma once
#include "CookVideoHttpProtocol.h"

/** 本代HTTP宿主核验私有播放记录；签发时已在线核验，不承担即时撤权。 */
class CookMediaLease : public CookVideoHttpAuthority
{
public:
    /** 绑定父进程创建的独占目录标识，不保存账号令牌。
    @param [in] issuer 本代次目录的强随机名称
    */
    explicit CookMediaLease(const std::string& issuer);

    /** 每次新请求核验完整绑定、期限及文件版本，不访问账号或数据库。
    @param [in] capability URL中的临时随机标识
    @param [in] method GET或HEAD
    @param [in] descriptor 受控目录内有界记录
    @param [in] path 已限制在资源根内的标准路径
    @param [in] version 文件内容版本
    @return 本次请求接纳、拒绝或暂不可用
    */
    virtual CookVideoHttpAdmission authorize(const std::string& capability, const std::string& method,
        const std::string& descriptor, const std::string& path, const std::string& version);

    /** 校验父RPC的已核验身份元数据并计算最早截止，绝不接受客户端自报。
    @param [in] grant CookServer执行上下文生成的元数据
    @param [in] now 本机UTC秒
    @param [in] lifetime 配置的最长秒数
    @param [out] expires 最早的业务/会话/必要VIP截止
    @return 是否可签发
    */
    static bool deadline(const std::string& grant, int64_t now, int32_t lifetime, int64_t& expires);

private:
    // 运行期不变；磁盘工作者并发只读
    std::string m_issuer;
};