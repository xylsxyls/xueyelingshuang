#include "SplitViewerServerDispatchHelper.h"
#include "SplitViewerServerRequest.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include <cstdio>
#include <chrono>
#include <cstring>

uint64_t SplitViewerServerDispatchHelper::now()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

size_t SplitViewerServerDispatchHelper::selectWorker(const std::vector<uint32_t>& loads)
{
    size_t selected = 0;
    for (size_t index = 1; index < loads.size(); ++index)
    {
        if (loads[index] < loads[selected])
        {
            selected = index;
        }
    }
    return selected;
}

void SplitViewerServerDispatchHelper::retire(uint32_t& id, uint32_t retryMs)
{
    if (id == 0)
    {
        return;
    }
    CTaskThreadResult result = CTaskThreadManager::instance().uninit(id);
    if (result.m_status != CTaskThreadOk && result.m_status != CTaskThreadNotFound)
    {
        std::fprintf(stderr, "Server thread retirement pending; id=%u status=%d native=%d\n",
            id, result.m_status, result.m_nativeError);
    }
    while (result.m_status != CTaskThreadOk && result.m_status != CTaskThreadNotFound)
    {
        CSystem::sleepPrecise(retryMs);
        result = CTaskThreadManager::instance().uninit(id);
    }
    id = 0;
}

bool SplitViewerServerDispatchHelper::supported(uint32_t type)
{
    switch (type)
    {
    case ACCOUNT_REGISTER_PASSWORD:
    case ACCOUNT_LOGIN_PASSWORD:
    case ACCOUNT_QUERY_STATE:
    case ACCOUNT_LOGOUT:
    case ACCOUNT_REFRESH_SESSION:
    case ACCOUNT_CREATE_MATH_ORDER:
    case ACCOUNT_REFRESH_QUESTION:
    case ACCOUNT_ANSWER_QUESTION:
    case ACCOUNT_QUERY_ORDER:
    case ACCOUNT_CANCEL_ORDER:
    case ACCOUNT_QUERY_CHANNELS:
    case ACCOUNT_REQUIRE_VIP:
    case ACCOUNT_SEND_SMS:
    case ACCOUNT_LOGIN_SMS:
    case ACCOUNT_BIND_PHONE:
    case ACCOUNT_LOGIN_WECHAT:
    case ACCOUNT_LOGIN_QQ:
    case ACCOUNT_VERIFY_PASSWORD_SMS:
    case ACCOUNT_RESET_PASSWORD:
        return true;
    default:
        return false;
    }
}

bool SplitViewerServerDispatchHelper::sameRequest(const SplitViewerServerRequest& first,
    const SplitViewerServerRequest& second)
{
    return first.m_generation == second.m_generation &&
        first.m_frame.m_productId == second.m_frame.m_productId &&
        first.m_frame.m_messageType == second.m_frame.m_messageType &&
        first.m_frame.m_requestId == second.m_frame.m_requestId &&
        first.m_origin.m_endpoint == second.m_origin.m_endpoint &&
        first.m_origin.m_platform == second.m_origin.m_platform &&
        std::memcmp(first.m_origin.m_device, second.m_origin.m_device, 16) == 0;
}