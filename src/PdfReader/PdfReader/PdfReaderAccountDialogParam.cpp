#include "PdfReaderAccountDialogParam.h"

PdfReaderAccountDialogParam::PdfReaderAccountDialogParam(PdfReaderAccountBridge* account, bool recharge,
                                                         bool closeAfterLogin) :
m_account(account), m_recharge(recharge), m_closeAfterLogin(closeAfterLogin)
{
    m_titleClose = true;
    m_titleBarHeight = g_config.m_titleCloseHeight;
    m_title = recharge ? g_config.m_rechargeTitle : g_config.m_accountTitle;
}