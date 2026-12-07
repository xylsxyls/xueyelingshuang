#include "SplitViewerCoreGatewayState.h"

SplitViewerCoreGatewayState::SplitViewerCoreGatewayState() :
m_preparing(false),
m_running(false),
m_ready(false),
m_closing(false),
m_stopped(true),
m_generation(0),
m_error(0),
m_detail(0)
{

}