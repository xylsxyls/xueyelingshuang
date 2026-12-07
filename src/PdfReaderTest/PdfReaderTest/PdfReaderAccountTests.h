#pragma once
#include <QString>
#include <stdint.h>
class PdfReaderAccountBridge;

/** 本轮隔离集成输入，由main持有，测试结束擦除密码；不是产品Config或全局账户状态
*/
struct PdfReaderAccountTestInput
{
    // 账号门面或库句柄；所有权及访问线程以本类职责说明为准
    PdfReaderAccountBridge* m_account;
    // UTF8账号名副本；不代表已经获得合法身份
    QString m_login;
    // 仅在本次操作期间持有的密码副本，用完或析构时擦除
    QString m_password;
};

/** 登录入口及托管充值界面回归；39/40复用外层提供的真实隔离Account链路
*/
class PdfReaderAccountTests
{
public:
    /** 执行36..40；39/40必须显式提供隔离输入，失败抛异常交统一回归报告
    */
    static void run(int32_t id, const QString& input, const QString& directory,
                    const PdfReaderAccountTestInput* account = nullptr);

private:
    /** 检查Core默认值、无效配置和受控启动选项
    */
    static void coreConfiguration();
    /** 点击真实入口检查DialogManager登记、关闭及离线内容
    */
    static void dialogs(bool recharge, const QString& input, const QString& directory);
    /** 点击真实界面完成注册或高等级登录和答题，验证VIP回到标题入口
    @param [in] highVip true使用已预置VIP3账号，false注册新账号

    */
    static void online(const PdfReaderAccountTestInput& account, const QString& directory, bool highVip);
};