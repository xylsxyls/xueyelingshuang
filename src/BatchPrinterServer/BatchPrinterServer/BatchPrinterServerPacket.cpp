#include "BatchPrinterServerPacket.h"

BatchPrinterServerPacket::BatchPrinterServerPacket() :
m_frame(), m_origin(), m_epoch(0), m_receivedAt(0), m_deadline(0), m_worker(0), m_completionSlot(UINT32_MAX), m_status(NI_RPC_FAILED),
m_disposition(BatchPrinterServerForward)
{

}

BatchPrinterServerPacket::~BatchPrinterServerPacket()
{
    if (!m_bytes.empty())
    {
        NetInterface::wipe(m_bytes.data(), static_cast<uint32_t>(m_bytes.size()));
    }
}

NetInterfaceFrame BatchPrinterServerPacket::view() const
{
    NetInterfaceFrame frame = m_frame;
    frame.m_payload = m_bytes.empty() ? nullptr : m_bytes.data();
    frame.m_payloadSize = static_cast<uint32_t>(m_bytes.size());
    return frame;
}