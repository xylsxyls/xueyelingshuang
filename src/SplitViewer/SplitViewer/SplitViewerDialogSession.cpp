#include "SplitViewerDialogSession.h"
#include "SplitViewerFileDialogFactory.h"
#include "SplitViewerAboutDialogFactory.h"
#include "SplitViewerAccountDialogFactory.h"
#include "Config.h"
#include "LogManager/LogManagerAPI.h"
#include <memory>
#include <new>

SplitViewerDialogSession::SplitViewerDialogSession() :
m_initialized(false)
{

}

SplitViewerDialogSession::~SplitViewerDialogSession()
{
    uninit();
}

bool SplitViewerDialogSession::init()
{
    if (m_initialized)
    {
        return true;
    }
    std::unique_ptr<SplitViewerFileDialogFactory> factory(new (std::nothrow) SplitViewerFileDialogFactory);
    std::unique_ptr<SplitViewerAboutDialogFactory> aboutFactory(new (std::nothrow) SplitViewerAboutDialogFactory);
    if (!factory || !aboutFactory)
    {
        LOGERROR("SplitViewer dialog factory allocation failed");
        return false;
    }
    if (!DialogManager::instance().registerCustomViewFactory(
            g_config.m_fileDialogType, factory.get(), POP_DIALOG_SHOW_MODE, &SplitViewerFileDialogFactory::destroy))
    {
        LOGERROR("SplitViewer file dialog factory registration failed; type=%d", g_config.m_fileDialogType);
        return false;
    }
    factory.release();

    if (!DialogManager::instance().registerCustomDialogFactory(
            g_config.m_aboutDialogType, aboutFactory.get(), &SplitViewerAboutDialogFactory::destroy))
    {
        DialogManager::instance().unregisterCustomViewFactory(g_config.m_fileDialogType);
        LOGERROR("SplitViewer about dialog factory registration failed; type=%d", g_config.m_aboutDialogType);
        return false;
    }
    aboutFactory.release();
    const int types[] = {g_config.m_accountDialogType, g_config.m_rechargeDialogType};
    for (size_t index = 0; index < 2; ++index)
    {
        std::unique_ptr<SplitViewerAccountDialogFactory> accountFactory(new (std::nothrow) SplitViewerAccountDialogFactory);
        if (!accountFactory || !DialogManager::instance().registerCustomDialogFactory(
            types[index], accountFactory.get(), &SplitViewerAccountDialogFactory::destroy))
        {
            if (index != 0)
            {
                DialogManager::instance().unregisterCustomDialogFactory(types[0]);
            }
            DialogManager::instance().unregisterCustomDialogFactory(g_config.m_aboutDialogType);
            DialogManager::instance().unregisterCustomViewFactory(g_config.m_fileDialogType);
            LOGERROR("Account dialog factory registration failed; type=%d", types[index]);
            return false;
        }
        accountFactory.release();
    }
    m_initialized = true;
    return true;
}

void SplitViewerDialogSession::uninit()
{
    if (!m_initialized)
    {
        return;
    }
    m_initialized = false;
    DestroyAllOperateParam close;
    DialogManager::instance().operateDialog(close);
    DialogManager::instance().unregisterCustomDialogFactory(g_config.m_aboutDialogType);
    DialogManager::instance().unregisterCustomDialogFactory(g_config.m_accountDialogType);
    DialogManager::instance().unregisterCustomDialogFactory(g_config.m_rechargeDialogType);
    DialogManager::instance().unregisterCustomViewFactory(g_config.m_fileDialogType);
}