#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include "CommonTaskMacro.h"

class CommonTaskAPI SleepBaseTask : public CTask
{
public:
	SleepBaseTask();

public:
	void stopTask() override;

	void Sleep(int32_t time);

protected:
    bool waitWhileRunning(int32_t milliseconds);
	Semaphore m_sleep;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4251)
#endif
	std::atomic<bool> m_exit;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
};