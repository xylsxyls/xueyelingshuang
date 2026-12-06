#include "EscTask.h"
#include "CKeyboard/CKeyboardAPI.h"
#include "Point/PointAPI.h"
#include "CMouse/CMouseAPI.h"
#include "Config.h"
#include "EscAtomicTask.h"

void EscTask::doTask()
{
    if (m_exit) { return; }
	std::shared_ptr<EscAtomicTask> spTask(new EscAtomicTask);
	spTask->setAccountIndex(m_accountIndex);
	if (!postChild(spTask)) { return; }
}

AssignTask* EscTask::copy()
{
	return new EscTask;
}