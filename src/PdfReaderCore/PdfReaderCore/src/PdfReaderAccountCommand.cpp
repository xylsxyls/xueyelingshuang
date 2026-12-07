#include "PdfReaderAccountCommand.h"
#include "PdfReaderAccountWire.h"
#include <cstring>

PdfReaderAccountCommand::PdfReaderAccountCommand() : m_operation(0), m_revision(0)
{
    std::memset(m_login, 0, sizeof(m_login));
    std::memset(m_password, 0, sizeof(m_password));
    std::memset(m_answer, 0, sizeof(m_answer));
}

PdfReaderAccountCommand::~PdfReaderAccountCommand()
{
    NetInterface::wipe(reinterpret_cast<uint8_t*>(m_password), sizeof(m_password));
}