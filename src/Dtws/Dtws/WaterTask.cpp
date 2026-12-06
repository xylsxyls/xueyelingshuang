#include "WaterTask.h"
#include "CSystem/CSystemAPI.h"
#include "CKeyboard/CKeyboardAPI.h"
#include "CMouse/CMouseAPI.h"
#include "DtwsParam.h"
#include "Config.h"
#include "TalkHeroAtomicTask.h"

void WaterTask::doTask()
{
    if (m_exit) { return; }
	Sleep(1000);
	while (!m_exit)
	{
		std::shared_ptr<TalkHeroAtomicTask> spTask(new TalkHeroAtomicTask);
		spTask->setAccountIndex(m_accountIndex);
		if (!postChild(spTask)) { return; }
		Sleep(10500);
	}
}

AssignTask* WaterTask::copy()
{
	return new WaterTask;
}