#include "CompetitionTask.h"
#include "CKeyboard/CKeyboardAPI.h"
#include "Point/PointAPI.h"
#include "CMouse/CMouseAPI.h"
#include "Config.h"
#include "CompetitionAtomicTask.h"

void CompetitionTask::doTask()
{
    if (m_exit) { return; }
	std::shared_ptr<CompetitionAtomicTask> spTask(new CompetitionAtomicTask);
	spTask->setAccountIndex(m_accountIndex);
	if (!postChild(spTask)) { return; }
}

AssignTask* CompetitionTask::copy()
{
	return new CompetitionTask;
}