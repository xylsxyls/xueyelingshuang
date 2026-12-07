#pragma once
#include "PdfReaderDialogParam.h"
class PdfReaderAccountBridge;

/** 复用PdfReader外壳，借用main拥有的账号门面，生命周期覆盖所有托管弹窗
*/
struct PdfReaderAccountDialogParam : public PdfReaderDialogParam
{
    /** 明确托管标题及登录或充值模式，不创建窗口
    */
    PdfReaderAccountDialogParam(PdfReaderAccountBridge* account, bool recharge, bool closeAfterLogin = false);
    // 账号门面或库句柄；所有权及访问线程以本类职责说明为准
    PdfReaderAccountBridge* m_account;
    // true构建充值内容，false构建登录和账号状态内容
    bool m_recharge;
    // 从充值引导登录时，身份确认后沿托管关闭协议返回充值流程
    bool m_closeAfterLogin;
};