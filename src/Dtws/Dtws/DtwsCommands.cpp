#include "Dtws.h"
#include "ClientReceive.h"
#include "Config.h"
#include "AssignThreadManager/AssignThreadManagerAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "AssignThreadHelper.h"
#include "FollowTask.h"
#include "HealTask.h"
#include "RiseTask.h"
#include "AttackTask.h"
#include "CompetitionTask.h"
#include "GoDestTask.h"
#include "ConvoyDestTask.h"
#include "SubmitTask.h"
#include "EscTask.h"
#include "PlantTask.h"
#include "RaffleTask.h"
#include "ConfirmTask.h"

void Dtws::receiveCommand(quint64 generation, uint command, bool stopFirst)
{
    if (!isEnabled() || !m_clientReceive || generation != m_clientReceive->generation())
    {
        return;
    }
    if (stopFirst)
    {
        receiveCommand(generation, DTWS_STOP, false);
    }
    switch (command)
	{
	case DTWS_STOP:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
	}
	break;
	case DTWS_FOLLOW:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<FollowTask> spTask(new FollowTask);
		AssignThreadHelper::postEveryAssignTask(spTask);
	}	
	break;
	case DTWS_HEAL:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		std::shared_ptr<HealTask> spHealTask(new HealTask);
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->postTask(spHealTask);
	}
	break;
	case DTWS_RISE:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<RiseTask> spRiseTask(new RiseTask);
		AssignThreadHelper::postEveryAssignTask(spRiseTask);
	}
	break;
	case DTWS_ATTACK:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		std::shared_ptr<AttackTask> spAttackTask(new AttackTask);
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->postTask(spAttackTask);
	}
	break;
	case DTWS_COMPETITION:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		std::shared_ptr<CompetitionTask> spCompetitionTask(new CompetitionTask);
		AssignThreadHelper::postEveryAssignTask(spCompetitionTask);
	}
	break;
	case DTWS_JIDI:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();

		std::vector<std::shared_ptr<CTask>> vecTask;
		int32_t accountIndex = -1;
		while (accountIndex++ != g_config.m_accountCount - 1)
		{
			std::shared_ptr<GoDestTask> spAssignTask(new GoDestTask);
			spAssignTask->setAccountIndex(accountIndex);
			spAssignTask->setParam("ganquangujieyinren", 0, true);
			vecTask.push_back(spAssignTask);
		}
		AssignThreadManager::instance().postAssignTask(vecTask);
	}
	break;
	case DTWS_CHANGSHOUGONG:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();

		std::vector<std::shared_ptr<CTask>> vecTask;
		int32_t accountIndex = -1;
		while (accountIndex++ != g_config.m_accountCount - 1)
		{
			std::shared_ptr<GoDestTask> spAssignTask(new GoDestTask);
			spAssignTask->setAccountIndex(accountIndex);
			spAssignTask->setParam("pingkouzhenren", 0, false);
			vecTask.push_back(spAssignTask);
		}
		AssignThreadManager::instance().postAssignTask(vecTask);
	}
	break;
	case DTWS_DACHE:
	{
		g_config.m_isBigLache = true;
		onChangeLacheText();
	}
	break;
	case DTWS_XIAOCHE:
	{
		g_config.m_isBigLache = false;
		onChangeLacheText();
	}
	break;
	case DTWS_BINGJIANCUN:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();

		std::vector<std::shared_ptr<CTask>> vecTask;
		int32_t accountIndex = -1;
		while (accountIndex++ != g_config.m_accountCount - 1)
		{
			std::shared_ptr<GoDestTask> spAssignTask(new GoDestTask);
			spAssignTask->setAccountIndex(accountIndex);
			spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "bingleibiaojv",
				g_config.m_isBigLache ? 3 : 2, false);
			vecTask.push_back(spAssignTask);
		}
		AssignThreadManager::instance().postAssignTask(vecTask);
	}
	break;
	case DTWS_MUFENGLIN:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();

		std::vector<std::shared_ptr<CTask>> vecTask;
		int32_t accountIndex = -1;
		while (accountIndex++ != g_config.m_accountCount - 1)
		{
			std::shared_ptr<ConvoyDestTask> spAssignTask(new ConvoyDestTask);
			spAssignTask->setAccountIndex(accountIndex);
			spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "bingleibiaojv",
				g_config.m_isBigLache ? 0 : 0);
			vecTask.push_back(spAssignTask);
		}
		AssignThreadManager::instance().postAssignTask(vecTask);
	}
	break;
	case DTWS_HUILUODAO:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();

		std::vector<std::shared_ptr<CTask>> vecTask;
		int32_t accountIndex = -1;
		while (accountIndex++ != g_config.m_accountCount - 1)
		{
			std::shared_ptr<ConvoyDestTask> spAssignTask(new ConvoyDestTask);
			spAssignTask->setAccountIndex(accountIndex);
			spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "bingleibiaojv",
				g_config.m_isBigLache ? 1 : 1);
			vecTask.push_back(spAssignTask);
		}
		AssignThreadManager::instance().postAssignTask(vecTask);
	}
	break;
	case DTWS_LONGMENSHIKU:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();

		std::vector<std::shared_ptr<CTask>> vecTask;
		int32_t accountIndex = -1;
		while (accountIndex++ != g_config.m_accountCount - 1)
		{
			std::shared_ptr<ConvoyDestTask> spAssignTask(new ConvoyDestTask);
			spAssignTask->setAccountIndex(accountIndex);
			spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "bingleibiaojv",
				g_config.m_isBigLache ? 4 : 3);
			vecTask.push_back(spAssignTask);
		}
		AssignThreadManager::instance().postAssignTask(vecTask);
	}
	break;
	case DTWS_DALEIGONG:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();

		std::vector<std::shared_ptr<CTask>> vecTask;
		int32_t accountIndex = -1;
		while (accountIndex++ != g_config.m_accountCount - 1)
		{
			std::shared_ptr<ConvoyDestTask> spAssignTask(new ConvoyDestTask);
			spAssignTask->setAccountIndex(accountIndex);
			spAssignTask->setParam(g_config.m_isBigLache ? "dongbeiyijun" : "pihuoshang",
				g_config.m_isBigLache ? 2 : 0);
			vecTask.push_back(spAssignTask);
		}
		AssignThreadManager::instance().postAssignTask(vecTask);
	}
	break;
	case DTWS_SUBMIT:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<SubmitTask> spTask(new SubmitTask);
		AssignThreadHelper::postEveryAssignTask(spTask);
	}
	break;
	case DTWS_SUBMIT_PLUS:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<SubmitTask> spTask(new SubmitTask);
		spTask->setParam(1);
		AssignThreadHelper::postEveryAssignTask(spTask);
	}
	break;
	case DTWS_ESC:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<EscTask> spTask(new EscTask);
		AssignThreadHelper::postEveryAssignTask(spTask);
	}
	break;
	case DTWS_PLANT:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<PlantTask> spTask(new PlantTask);
		AssignThreadHelper::postEveryAssignTask(spTask);
	}
	break;
	case DTWS_RAFFLE:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<RaffleTask> spTask(new RaffleTask);
		AssignThreadHelper::postEveryAssignTask(spTask);
	}
	break;
	case DTWS_CONFIRM:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<ConfirmTask> spTask(new ConfirmTask);
		spTask->setConfirmParam({ { 946, 542 }, { 950, 396 }, { 627, 704 }, { 1262, 703 } });
		AssignThreadHelper::postEveryAssignTask(spTask);
	}
	break;
	case DTWS_TEAM:
	{
		CTaskThreadManager::instance().getThreadInterface(g_config.m_taskThreadId)->stopAllTask();
		CTaskThreadManager::instance().getThreadInterface(g_config.m_threadId)->stopAllTask();
		AssignThreadManager::instance().stopAllTask();
		std::shared_ptr<ConfirmTask> spTask(new ConfirmTask);
		spTask->setConfirmParam({ { 979, 682 }, { 982, 530 }, { 664, 839 }, { 1296, 837 } });
		AssignThreadHelper::postEveryAssignTask(spTask);
	}
	break;
	default:
		break;
	}
}