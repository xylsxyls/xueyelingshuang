#include "SplitViewerTestRuntime.h"
#include "SplitViewerTestConfig.h"
#include "../../SplitViewer/SplitViewer/Config.h"
#include "../../SplitViewer/SplitViewer/SplitViewerTaskLifecycleManager.h"
#include "../../SplitViewer/SplitViewer/SplitViewerDialogHelper.h"
#include "DialogManager/DialogManagerAPI.h"
#include "LogManager/LogManagerAPI.h"

SplitViewerTestRuntime::SplitViewerTestRuntime()
{

}

bool SplitViewerTestRuntime::init()
{
    // 旧UI/模型用例不隐式连接正式账户；账户集成用例用隔离配置显式启用。
    g_config.m_accountEnabled = false;
    LogManager::instance().set(g_testConfig.m_logEnabled, g_testConfig.m_logConsoleEnabled);
    LogManager::instance().init();
    DialogManager::setLogCallback(SplitViewerDialogHelper::forwardLog);
    return SplitViewerTaskLifecycleManager::instance().init();
}

SplitViewerTestRuntime::~SplitViewerTestRuntime()
{
    SplitViewerTaskLifecycleManager::instance().finish();
    DialogManager::instance().uninit();
    DialogManager::releaseInstance();
    DialogManager::setLogCallback(nullptr);
    LogManager::instance().uninitAll();
}