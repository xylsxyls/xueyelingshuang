#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayerCoreCContext.h"

LumaPlayerCoreCContext::LumaPlayerCoreCContext() :
m_callbacks(1),
m_core(nullptr),
m_audioRender(nullptr),
m_videoRender(nullptr),
m_karaokeMutex(),
m_karaokePcmTimeline(),
m_karaokeRecordingScratch()
{

}