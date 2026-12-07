#pragma once
#include "Config.h"
#include <QPixmap>

/** 账号快照的界面格式转换，不判断服务端授权、不修改会员权益
*/
class PdfReaderAccountUiHelper
{
public:
    /** 显示非法/合法普通账户或有效VIP等级
    */
    static QString category(const PdfReaderCoreAccountSnapshot& state);
    /** 拼接账号名和身份；用户数据始终按纯文本显示
    */
    static QString identity(const PdfReaderCoreAccountSnapshot& state);
    /** 服务端UTC到期时间，仅显示有效VIP
    */
    static QString expiry(const PdfReaderCoreAccountSnapshot& state);
    /** 用Core单调投影时间显示剩余秒数，不能作为离线授权
    */
    static QString remaining(const PdfReaderCoreAccountSnapshot& state);
    /** 将已有AccountResult映射到集中配置的提示
    */
    static QString result(int32_t code);
    /** 生成明显标注演示的固定码样图案，图案不包含真实支付地址
    */
    static QPixmap demoQr();
};