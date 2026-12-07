#include "SplitViewerAccountDialogParam.h"
#include "SplitViewerAccountController.h"

SplitViewerAccountDialogParam::SplitViewerAccountDialogParam() :
m_recharge(false)
{
    setDialogType(g_config.m_accountDialogType);
}