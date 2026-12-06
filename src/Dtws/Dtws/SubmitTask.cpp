#include "SubmitTask.h"
#include "CMouse/CMouseAPI.h"
#include "CSystem/CSystemAPI.h"
#include "DtwsParam.h"
#include "Config.h"
#include "SubmitAtomicTask.h"

SubmitTask::SubmitTask():
m_lineIndex(0)
{

}

void SubmitTask::doTask()
{
    if (m_exit) { return; }
	std::shared_ptr<SubmitAtomicTask> spTask(new SubmitAtomicTask);
	spTask->setAccountIndex(m_accountIndex);
	spTask->setParam(m_lineIndex);
	if (!postChild(spTask)) { return; }
}

void SubmitTask::setParam(int32_t lineIndex)
{
	m_lineIndex = lineIndex;
}

AssignTask* SubmitTask::copy()
{
	SubmitTask* submitTask = new SubmitTask;
	submitTask->setParam(m_lineIndex);
	return submitTask;
}