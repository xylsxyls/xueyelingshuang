#include "SplitViewerAccountController.h"
#include "SplitViewerAccountDialogParam.h"
#include "SplitViewerTaskLifecycleManager.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QWidget>

SplitViewerAccountController::SplitViewerAccountController(QWidget* host, QWidget* canvas) :
QObject(host),
m_host(host),
m_canvas(canvas),
m_context(new SplitViewerTaskContext),
m_stopping(false)
{
    m_dialogIds[0] = 0;
    m_dialogIds[1] = 0;
}

SplitViewerAccountController::~SplitViewerAccountController()
{
    stop();
}

bool SplitViewerAccountController::init()
{
    if (!g_config.m_accountEnabled)
    {
        return true;
    }
    if (m_task || m_stopping)
    {
        return false;
    }
    SplitViewerCoreAccountConfig config = g_config.m_accountConfig;
    if (!config.m_deviceHex.empty() && !config.isValid())
    {
        return false;
    }
    try
    {
        if (!SplitViewerTaskLifecycleManager::instance().prepare(m_context))
        {
            return false;
        }
        m_task.reset(new SplitViewerAccountTask(config, g_config.m_accountNetworkPollMs, g_config.m_accountDeviceFile));
        m_context->m_logicId = CTaskThreadManager::instance().init();
        const auto executor = CTaskThreadManager::instance().getThreadInterface(m_context->m_logicId);
        if (!executor)
        {
            stop();
            return false;
        }
        const CTaskThreadResult submitted = executor->tryPostTaskResult(m_task);
        if (!submitted.m_committed)
        {
            LOGERROR("Account task admission rejected; status=%d", submitted.m_status);
            stop();
            return false;
        }
        return true;
    }
    catch (...)
    {
        stop();
        LOGERROR("Account task initialization failed");
        return false;
    }
}

SplitViewerCoreAccountState SplitViewerAccountController::state() const
{
    return m_task ? m_task->snapshot() : SplitViewerCoreAccountState();
}

bool SplitViewerAccountController::submit(const SplitViewerCoreAccountCommand& command)
{
    return !m_stopping && m_task && m_task->submit(command);
}

void SplitViewerAccountController::show(bool recharge)
{
    if (m_stopping || !m_host)
    {
        return;
    }
    SplitViewerAccountDialogParam param;
    param.setDialogType(recharge ? g_config.m_rechargeDialogType : g_config.m_accountDialogType);
    param.m_controller = this;
    param.m_recharge = recharge;
    param.m_title = recharge ? g_config.m_accountRechargeTitle : g_config.m_accountTitle;
    param.m_parent = m_host->windowHandle();
    param.m_businessId = reinterpret_cast<quintptr>(this);
    param.m_userId = recharge ? 2 : 1;
    param.m_hasShadow = g_config.m_aboutShadowEnabled;
    param.m_shadowSize = g_config.m_aboutShadowSize;
    param.m_titleBarHeight = g_config.m_aboutTitleHeight;
    QWidget* center = m_canvas ? m_canvas.data() : m_host.data();
    param.m_centerRect = QRect(center->mapToGlobal(QPoint(0, 0)), center->size());
    DialogManager::instance().makeDialog(param);
    m_dialogIds[recharge ? 1 : 0] = param.m_dialogId;
    if (param.m_dialogId == 0)
    {
        LOGERROR("Account dialog creation failed; recharge=%d", recharge);
    }
}

void SplitViewerAccountController::stop()
{
    if (m_stopping)
    {
        return;
    }
    m_stopping = true;
    for (quint64& id : m_dialogIds)
    {
        if (id != 0)
        {
            DestroyDialogByDialogIdOperateParam close;
            close.m_dialogId = id;
            DialogManager::instance().operateDialog(close);
            id = 0;
        }
    }
    if (m_task)
    {
        m_task->stopTask();
    }
    if (m_context->m_logicId != 0)
    {
        SplitViewerTaskLifecycleManager::instance().retire(m_context);
    }
    else
    {
        m_context->m_retired.store(true);
    }
}

bool SplitViewerAccountController::closingBusy() const
{
    return m_stopping && !m_context->m_retired.load();
}