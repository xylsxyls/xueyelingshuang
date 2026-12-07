#include "CookVideoUploadService.h"
#include "NetInterface/NetInterfaceAPI.h"

CookVideoUploadService::Session::Session() :
m_expectedBytes(0),
m_receivedBytes(0),
m_createdAtSeconds(0),
m_gatewayWriting(false),
m_cancelRequested(false)
{
}

bool CookVideoUploadService::reserveGatewayFile(const std::string& userId, const std::string& uploadId, uint64_t total, std::string& path)
{
    if (!m_owner.current()) return m_owner.run([&] { return reserveGatewayFile(userId, uploadId, total, path); });
    path.clear();
    const auto found = m_sessions.find(uploadId);
    if (found == m_sessions.end() || found->second.m_userId != userId || found->second.m_cancelRequested ||
        found->second.m_gatewayWriting || found->second.m_receivedBytes != 0 || found->second.m_expectedBytes <= 0 ||
        static_cast<uint64_t>(found->second.m_expectedBytes) != total)
    {
        return false;
    }
    auto transfer = std::make_shared<Transfer>(userId, total);
    if (!m_transfers.tryInsert(uploadId, transfer, true, false).m_committed) return false;
    found->second.m_transfer = transfer;
    found->second.m_gatewayWriting = true;
    path = found->second.m_tempPath;
    return true;
}

int32_t CookVideoUploadService::tryEndGatewayFile(const std::string& userId, const std::string& uploadId, uint64_t total, bool success)
{
    LockFreeHashMap<std::string, std::shared_ptr<Transfer>>::Snapshot found;
    auto match = m_transfers.find(uploadId, found);
    if (match.m_status == LockFreeHashMapNotFound) return NI_NOT_FOUND;
    if (match.m_status != LockFreeHashMapOk) return NI_NEED_MORE;
    const auto transfer = *found.m_value;
    if (transfer->user != userId || transfer->bytes != total) return NI_NOT_FOUND;
    int expected = Writing;
    if (transfer->state.compare_exchange_strong(expected, success ? Succeeded : Failed))
        return success ? NI_OK : NI_CANCELLED;
    if (expected == CancelRequested)
    {
        transfer->state.store(Failed);
        return NI_CANCELLED;
    }
    return NI_NOT_FOUND;
}
