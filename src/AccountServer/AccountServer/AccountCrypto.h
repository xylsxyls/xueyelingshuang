#pragma once
#include <stdint.h>
#include <string>

class AccountCrypto
{
  public:
    /** 系统密码学随机转小写十六进制，用于账号、会话和订单
    @param [in] bytes 1至64
    @return bytes*2个字符，失败返回空字符串
    */
    static std::string randomHex(uint32_t bytes);

    /** SHA256令牌摘要，数据库不保存原token
    @param [in] text 原字节
    @return 64字符摘要，失败为空
    */
    static std::string digest(const std::string& text);

    /** PBKDF2-HMAC-SHA256；全部密码固定100000轮，不接受外部轮数选择
    @param [in] password 1至1024字节的原始密码
    @param [in] salt 16至128字节
    @return 32字节派生值的64字符十六进制，失败为空
    */
    static std::string password(const std::string& password, const std::string& salt);

    /** 固定长度内容比较；长度公开，不提前按匹配前缀返回
    @param [in] left 摘要
    @param [in] right 摘要
    @return 相同
    */
    static bool equal(const std::string& left, const std::string& right);

    /** 检查小写十六进制身份
    @param [in] text 输入
    @param [in] length 要求的字符数
    @return 是否完全匹配
    */
    static bool isHex(const std::string& text, uint32_t length);
};