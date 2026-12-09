#include "AccountDatabaseTask.h"
#include "CSystem/CSystemAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <chrono>
#include <cstdio>

AccountDatabaseTask::AccountDatabaseTask(const AccountServerConfiguration& configuration, AccountServerState& state, uint32_t workerIndex) :
m_configuration(configuration),
m_state(state),
m_workerIndex(workerIndex)
{
}

int32_t AccountDatabaseTask::execute(AccountServiceHandle service, AccountServerRequest& request)
{
    NetInterfaceMessageHandle message = nullptr;
    if (NetInterface::messageCreate(&message) != NI_OK)
    {
        return NI_NO_MEMORY;
    }
    int32_t status = NetInterface::messageParse(message, request.m_input.data(), static_cast<uint32_t>(request.m_input.size()));
    uint8_t product[4];
    for (uint32_t index = 0; index < 4; ++index)
    {
        product[index] = static_cast<uint8_t>(request.m_frame.m_productId >> (index * 8));
    }
    if (status == NI_OK)
    {
        // 产品取网关已验证的原请求帧，忽略客户端自造的PRODUCT字段。
        status = NetInterface::messageSetValue(message, 0, ACCOUNT_FIELD_PRODUCT, 1, product, sizeof(product));
    }
    uint8_t input[8192];
    uint32_t size = 0;
    if (status == NI_OK)
    {
        status = NetInterface::messageEncode(message, input, sizeof(input), &size);
    }
    NetInterface::messageDestroy(message);
    if (status != NI_OK)
    {
        NetInterface::wipe(input, sizeof(input));
        return NI_PROTOCOL_ERROR;
    }
    const int32_t result = accountServiceExecuteCancellable(service, request.m_frame.m_messageType, &request.m_origin, input, size,
                                                            &AccountServerRequest::cancelled, &request);
    accountServiceCopyEffect(service, &request.m_effect);
    NetInterface::wipe(input, sizeof(input));
    NetInterface::wipe(request.m_input.empty() ? nullptr : request.m_input.data(), static_cast<uint32_t>(request.m_input.size()));
    request.m_input.clear();
    uint8_t response[8192];
    uint32_t required = 0;
    const int32_t copied = accountServiceCopyResponse(service, response, sizeof(response), &required);
    const uint32_t rpc = copied == NI_OK ? NI_RPC_SUCCESS : result == ACCOUNT_CANCELLED ? NI_RPC_CANCELLED : NI_RPC_FAILED;
    try
    {
        request.m_response.resize(copied == NI_OK ? required + 16 : 16);
        status = NetInterfaceRpc::encode(NI_RESPONSE, rpc, 0, copied == NI_OK ? response : nullptr, copied == NI_OK ? required : 0,
                                         request.m_response.data(), static_cast<uint32_t>(request.m_response.size()), size);
    }
    catch (...)
    {
        NetInterface::wipe(response, sizeof(response));
        throw;
    }
    NetInterface::wipe(response, sizeof(response));
    return status;
}

void AccountDatabaseTask::doTask()
{
    AccountServiceHandle service = nullptr;
    std::fprintf(stderr, "ACCOUNT_DATABASE_WORKER index=%u worker=%u\n", m_workerIndex, CSystem::SystemThreadId());
    try
    {
        int32_t opened = ACCOUNT_UNAVAILABLE;
        if (m_workerIndex == 0)
        {
            opened = accountServiceOpen(reinterpret_cast<const uint8_t*>(m_configuration.m_databasePath.data()),
                static_cast<uint32_t>(m_configuration.m_databasePath.size()), m_configuration.m_mathEnabled ? 1 : 0, &service);
            if (opened == ACCOUNT_OK)
            {
                opened = accountServiceSetProviders(service, &m_configuration.m_providers);
            }
            for (uint32_t product : m_configuration.m_mathDisabledProducts)
            {
                if (opened == ACCOUNT_OK)
                {
                    opened = accountServiceSetMathProduct(service, product, 0);
                }
            }
            if (opened == ACCOUNT_OK)
            {
                // shared_ptr控制块分配失败会调用deleter；先移走局部释放责任，避免异常后二次关闭。
                const AccountServiceHandle root = service;
                service = nullptr;
                m_state.m_serviceRoot.reset(root, &accountServiceClose);
                service = m_state.m_serviceRoot.get();
                for (uint32_t index = 1; index < m_state.m_workers; ++index)
                {
                    const SemaphoreResult signalled = m_state.m_mailboxes[index]->m_started.trySignal(true, false);
                    if (!signalled.committed)
                    {
                        m_state.fail(NI_INVALID_STATE, "worker_start_signal", signalled.status, signalled.nativeError);
                        break;
                    }
                }
            }
        }
        else
        {
            bool published = false;
            while (!m_state.m_stop.load())
            {
                const SemaphoreResult ready = m_state.m_mailboxes[m_workerIndex]->m_started.waitResult(32);
                if (ready.committed)
                {
                    published = true;
                    break;
                }
                if (ready.status != SEMAPHORE_TIMEOUT)
                {
                    m_state.fail(NI_INVALID_STATE, "worker_start_wait", ready.status, ready.nativeError);
                    break;
                }
            }
            // 停止许可也会唤醒；只有未停止且取得发布许可才能读取根句柄。
            if (published && !m_state.m_stop.load())
            {
                opened = accountServiceCreateWorker(m_state.m_serviceRoot.get(), &service);
            }
        }
        if (opened != ACCOUNT_OK)
        {
            m_state.fail(opened, "database_open", static_cast<int32_t>(m_workerIndex));
        }
        else
        {
            if (m_state.m_workersReady.fetch_add(1) + 1 == m_state.m_workers)
            {
                m_state.m_databaseReady.store(true);
                m_state.wakeNetwork();
            }
        }
        while (!m_state.m_stop.load())
        {
            std::shared_ptr<AccountServerRequest> request;
            AccountWorkerMailbox& mailbox = *m_state.m_mailboxes[m_workerIndex];
            const SemaphoreResult ready = mailbox.m_ready.waitResult(32);
            if (m_state.m_stop.load())
            {
                break;
            }
            if (!ready.committed)
            {
                if (ready.status != SEMAPHORE_TIMEOUT)
                {
                    m_state.fail(NI_INVALID_STATE, "mailbox_wait", ready.status, ready.nativeError);
                }
                continue;
            }
            if (!mailbox.m_requests.pop(&request))
            {
                m_state.fail(NI_INVALID_STATE, "mailbox_pop");
                break;
            }
            if (AccountServerRequest::cancelled(request.get()) != 0)
            {
                request->m_cancelled.store(true);
            }
            else if (execute(service, *request) != NI_OK)
            {
                request->m_response.resize(16);
                uint32_t size = 0;
                NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_FAILED, 0, nullptr, 0, request->m_response.data(), 16, size);
            }
            if (AccountServerRequest::cancelled(request.get()) != 0)
            {
                request->m_cancelled.store(true);
            }
            while (!m_state.m_stop.load())
            {
                const LockFreeQueueResult queued = m_state.m_results.tryPush(request, true, false);
                if (queued == LockFreeQueueSuccess)
                {
                    m_state.wakeNetwork();
                    break;
                }
                if (queued != LockFreeQueueBusy && queued != LockFreeQueueCapacityLimit && queued != LockFreeQueueResourceUnavailable)
                {
                    m_state.fail(NI_NO_MEMORY);
                    break;
                }
                // 尚未接纳才可重试；保留已提交业务结果，避免丢失撤权通知。
                CSystem::sleepPrecise(1);
            }
        }
    }
    catch (...)
    {
        m_state.fail(ACCOUNT_UNAVAILABLE);
    }
    // 根句柄由共享状态持有到全部执行者结束，初始化失败时只回收尚未发布的句柄
    if (m_workerIndex != 0 || m_state.m_serviceRoot.get() != service)
    {
        accountServiceClose(service);
    }
    if (m_state.m_workersDone.fetch_add(1) + 1 == m_state.m_workers)
    {
        m_state.m_databaseDone.store(true);
    }
}

void AccountDatabaseTask::stopTask()
{
    m_state.stop();
}