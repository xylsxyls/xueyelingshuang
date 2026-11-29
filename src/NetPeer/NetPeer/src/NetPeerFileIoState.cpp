#include "NetPeerFileIoState.h"

NetPeerFileIoState::NetPeerFileIoState() :
m_backend(nullptr),
m_lastSubmittedId(0),
m_highestId(0),
m_error(NI_OK),
m_phase(NET_FILE_BACKEND_STARTING),
m_calling(false)
{

}