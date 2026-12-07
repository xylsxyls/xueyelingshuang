#include "PdfReaderAccountEvent.h"
#include <utility>
#include "NetInterface/NetInterfaceAPI.h"

PdfReaderAccountEvent::PdfReaderAccountEvent() : m_kind(0), m_generation(0), m_request(0), m_operation(0), m_status(0)
{

}

PdfReaderAccountEvent::~PdfReaderAccountEvent()
{
    if (!m_body.empty())
    {
        NetInterface::wipe(m_body.data(), static_cast<uint32_t>(m_body.size()));
    }
}

void PdfReaderAccountEvent::swap(PdfReaderAccountEvent& other)
{
    std::swap(m_kind, other.m_kind);
    std::swap(m_generation, other.m_generation);
    std::swap(m_request, other.m_request);
    std::swap(m_operation, other.m_operation);
    std::swap(m_status, other.m_status);
    m_body.swap(other.m_body);
}