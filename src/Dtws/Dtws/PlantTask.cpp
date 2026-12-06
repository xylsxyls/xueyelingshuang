#include "PlantTask.h"
#include "CKeyboard/CKeyboardAPI.h"
#include "Point/PointAPI.h"
#include "CMouse/CMouseAPI.h"
#include "Config.h"
#include "PlantAtomicTask.h"

void PlantTask::doTask()
{
    if (m_exit) { return; }
	std::shared_ptr<PlantAtomicTask> spTask(new PlantAtomicTask);
	spTask->setAccountIndex(m_accountIndex);
	if (!postChild(spTask)) { return; }
}

AssignTask* PlantTask::copy()
{
	return new PlantTask;
}