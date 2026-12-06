#include "ClientReceive.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CompetitionPrepareTask.h"
#include "CKeyboard/CKeyboardAPI.h"
#include "CMouse/CMouseAPI.h"
#include "Config.h"
#include "ScreenScript/ScreenScriptAPI.h"

CompetitionPrepareTask::CompetitionPrepareTask() :
m_exit(false)
{

}

void CompetitionPrepareTask::doTask()
{
	if (!ScreenScript::WaitClickPic(g_config.m_currentExePath + g_config.m_competitionPath,
		true, false, g_config.m_competitionRect, 0.7, 600000, &m_exit, 100, 10))
	{
		return;
	}
	if (!m_exit.load() && g_config.m_network) { g_config.m_network->submit(DTWS_COMPETITION, true); }
}

void CompetitionPrepareTask::stopTask()
{
	m_exit = true;
	m_sleep.signal();
}

void CompetitionPrepareTask::Sleep(int32_t time)
{
	if (m_exit)
	{
		return;
	}
	m_sleep.wait(time);
}