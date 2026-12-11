#include "SplitViewerServerTestCases.h"
#include "Config.h"
#include "SplitViewerServerDispatchHelper.h"
#include "SplitViewerServerTestBlockTask.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "NetInterface/NetInterfaceRpc.h"
#include "CSystem/CSystemAPI.h"
#include "NetSender/NetSenderLocal.h"
#include "NetSender/NetSenderLocalPacket.h"

std::shared_ptr<SplitViewerServerRequest> SplitViewerServerTestCases::request(uint32_t type, uint64_t parent)
{
    uint8_t bytes[16];
    uint32_t required = 0;
    NetInterfaceRpc::encode(NI_REQUEST, 5000, parent, nullptr, 0, bytes, sizeof(bytes), required);
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST;
    frame.m_productId = PROJECT_SPLIT_VIEWER;
    frame.m_messageType = type;
    frame.m_requestId = 123;
    frame.m_payload = bytes;
    frame.m_payloadSize = required;
    NetInterfaceOrigin origin = {};
    origin.m_endpoint = 456;
    origin.m_platform = 1;
    origin.m_device[0] = 1;
    return std::shared_ptr<SplitViewerServerRequest>(new SplitViewerServerRequest(frame, origin, 1, 0));
}

bool SplitViewerServerTestCases::independent()
{
    Semaphore started;
    Semaphore release;
    uint32_t first = 0;
    uint32_t second = 0;
    bool passed = false;
    try
    {
        first = CTaskThreadManager::instance().init();
        second = CTaskThreadManager::instance().init();
        std::shared_ptr<CTaskThread> slow = CTaskThreadManager::instance().getThreadInterface(first);
        std::shared_ptr<CTaskThread> fast = CTaskThreadManager::instance().getThreadInterface(second);
        if (slow && fast)
        {
            const bool accepted = slow->tryPostTaskResult(
                std::make_shared<SplitViewerServerTestBlockTask>(started, release)).m_committed;
            if (accepted && started.wait(3000))
            {
                const std::vector<uint32_t> loads = {1, 0};
                const size_t selected = SplitViewerServerDispatchHelper::selectWorker(loads);
                const auto work = request(ACCOUNT_QUERY_STATE);
                const bool submitted = (selected == 1 ? fast : slow)->tryPostTaskResult(
                    std::make_shared<SplitViewerServerDispatchTask>(work)).m_committed;
                const uint64_t deadline = SplitViewerServerDispatchHelper::now() + 3000;
                while (submitted && !work->m_done.load() && SplitViewerServerDispatchHelper::now() < deadline)
                {
                    CSystem::sleepPrecise(2);
                }
                passed = selected == 1 && work->m_done.load() && work->m_result == SPLITVIEWER_SERVER_FORWARD;
            }
        }
        slow.reset();
        fast.reset();
    }
    catch (...)
    {
        passed = false;
    }
    release.signal();
    if (first != 0)
    {
        SplitViewerServerDispatchHelper::retire(first, g_config.m_retireRetryMs);
    }
    if (second != 0)
    {
        SplitViewerServerDispatchHelper::retire(second, g_config.m_retireRetryMs);
    }
    return passed;
}

bool SplitViewerServerTestCases::run(uint32_t id)
{
    if (id == 11)
    {
        const uint64_t eightGiB = 8ULL * 1024 * 1024 * 1024;
        Config profile = g_config;
        profile.selectMemoryProfile(eightGiB - 1, false);
        ProcessWorkConfig ipc;
        NetSenderLocalInboxPools inbox;
        profile.setInboxBudgets(inbox);
        if (!profile.m_lowMemory || profile.m_initialBlocks != ProcessWorkMemory::LowMemoryBlocks ||
            profile.m_initialBlocks + profile.m_growthBlocks * profile.m_maxGrowthBatches != 32 ||
            profile.m_controlReserve == 0 || profile.m_maxPendingBytes != profile.m_maxPending * 8208 ||
            !profile.setIpcBudgets(ipc) || ipc.m_receiveMemory.receivePayloadLimit(kNetSenderLocalReceiveBytes) != kNetSenderLocalReceiveBytes - 12 ||
            inbox.m_data.m_classes[2].maximumCapacity < profile.m_maxPending ||
            !inbox.m_data.validPools() || !inbox.m_control.validPools() || !inbox.m_open.validPools())
        {
            return false;
        }
        profile.selectMemoryProfile(0, false);
        if (profile.m_lowMemory) { return false; }
        profile.selectMemoryProfile(eightGiB, false);
        if (profile.m_lowMemory || profile.m_initialBlocks != 64 || profile.m_maxPending != 64) { return false; }
        return profile.load(std::vector<std::string>(1, "--low-memory")) && profile.m_lowMemory;
    }
    if (id == 9)
    {
        for (uint32_t operation = ACCOUNT_REGISTER_PASSWORD; operation <= ACCOUNT_RESET_PASSWORD; ++operation)
        {
            const bool allowed = operation != ACCOUNT_EVENT_SESSION_REPLACED;
            const auto work = request(operation);
            SplitViewerServerDispatchTask task(work);
            task.doTask();
            if (SplitViewerServerDispatchHelper::supported(operation) != allowed ||
                work->m_result != (allowed ? SPLITVIEWER_SERVER_FORWARD : SPLITVIEWER_SERVER_REJECT))
            {
                return false;
            }
        }
        return !SplitViewerServerDispatchHelper::supported(0) &&
            !SplitViewerServerDispatchHelper::supported(ACCOUNT_RESET_PASSWORD + 1);
    }
    if (id == 10)
    {
        const auto first = request(ACCOUNT_QUERY_STATE);
        const auto second = request(ACCOUNT_QUERY_STATE);
        if (!SplitViewerServerDispatchHelper::sameRequest(*first, *second))
        {
            return false;
        }
        ++second->m_origin.m_endpoint;
        if (SplitViewerServerDispatchHelper::sameRequest(*first, *second))
        {
            return false;
        }
        second->m_origin = first->m_origin;
        second->m_origin.m_device[15] ^= 1;
        if (SplitViewerServerDispatchHelper::sameRequest(*first, *second))
        {
            return false;
        }
        second->m_origin = first->m_origin;
        ++second->m_generation;
        return !SplitViewerServerDispatchHelper::sameRequest(*first, *second);
    }
    if (id == 6)
    {
        return independent();
    }
    const auto work = request(id == 2 ? 99999 : ACCOUNT_QUERY_STATE, id == 3 ? 999 : 0);
    if (id == 1)
    {
        if (work->m_frame.m_payload != work->m_payload.data() || work->m_done.load())
        {
            return false;
        }
    }
    if (id == 4)
    {
        work->m_frame.m_productId = PROJECT_LUMA_PLAYER;
    }
    if (id == 7)
    {
        work->m_rejectOnly = true;
    }
    if (id == 8)
    {
        work->m_frame.m_kind = NI_CANCEL;
        work->m_frame.m_payload = nullptr;
        work->m_frame.m_payloadSize = 0;
        work->m_payload.clear();
    }
    SplitViewerServerDispatchTask task(work);
    if (id == 5)
    {
        task.stopTask();
    }
    task.doTask();
    const SplitViewerServerRequestResult expected = id == 1 || id == 8 ? SPLITVIEWER_SERVER_FORWARD :
        id == 2 || id == 3 || id == 7 ? SPLITVIEWER_SERVER_REJECT : SPLITVIEWER_SERVER_IGNORE;
    return id >= 1 && id <= 8 && work->m_done.load() && work->m_result == expected;
}
