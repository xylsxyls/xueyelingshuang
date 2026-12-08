#include "BatchPrinterAccountSenderTest.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <stdexcept>

BatchPrinterAccountSenderTest::BatchPrinterAccountSenderTest() :
m_id(0x1234567800000000ULL), m_begins(0), m_prepared(0), m_posts(0), m_cancels(0),
m_prepareResult(NI_OK), m_postResult(NI_OK), m_bad(false)
{

}

int32_t BatchPrinterAccountSenderTest::begin(void* context, uint32_t product, uint32_t operation,
                                        uint32_t timeout, uint64_t* id)
{
    BatchPrinterAccountSenderTest* self = static_cast<BatchPrinterAccountSenderTest*>(context);
    ++self->m_begins;
    self->m_bad = self->m_bad || product != PROJECT_BATCH_PRINTER || operation != ACCOUNT_QUERY_CHANNELS || timeout != 1000;
    *id = ++self->m_id;
    return NI_OK;
}

int32_t BatchPrinterAccountSenderTest::prepared(void* context, uint64_t id, uint32_t operation)
{
    BatchPrinterAccountSenderTest* self = static_cast<BatchPrinterAccountSenderTest*>(context);
    ++self->m_prepared;
    self->m_bad = self->m_bad || id != self->m_id || operation != ACCOUNT_QUERY_CHANNELS ||
                  self->m_prepared != self->m_begins;
    return self->m_prepareResult;
}

int32_t BatchPrinterAccountSenderTest::post(void* context, uint64_t id, const uint8_t* bytes, uint32_t size)
{
    BatchPrinterAccountSenderTest* self = static_cast<BatchPrinterAccountSenderTest*>(context);
    ++self->m_posts;
    self->m_bad = self->m_bad || id != self->m_id || self->m_prepared != self->m_begins ||
                  bytes == nullptr || size == 0 || size > 8192;
    if (bytes && size && size <= 8192)
    {
        self->m_body.assign(bytes, bytes + size);
    }
    return self->m_postResult;
}

int32_t BatchPrinterAccountSenderTest::cancel(void* context, uint64_t id)
{
    BatchPrinterAccountSenderTest* self = static_cast<BatchPrinterAccountSenderTest*>(context);
    ++self->m_cancels;
    self->m_bad = self->m_bad || id != self->m_id;
    return NI_OK;
}

void BatchPrinterAccountSenderTest::run()
{
    BatchPrinterAccountSenderTest sender;
    AccountClientHandle account = nullptr;
    if (accountClientCreate(PROJECT_BATCH_PRINTER, &account) != ACCOUNT_OK)
    {
        throw std::runtime_error("Account creation failed");
    }
    bool good = true;
    try
    {
        AccountSenderCallbacks callbacks = {};
        callbacks.structSize = sizeof(callbacks);
        callbacks.version = 1;
        callbacks.context = callbacks.preparedContext = &sender;
        callbacks.begin = begin;
        callbacks.prepared = prepared;
        callbacks.post = post;
        callbacks.cancel = cancel;
        uint64_t request = 0;
        good = accountClientBindSender(account, &callbacks) == NI_OK &&
               accountClientRequest(account, ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1000, &request) == NI_INVALID_STATE &&
               sender.m_begins == 0 && accountClientSetConnection(account, 1) == ACCOUNT_OK;
        good = good && accountClientRequest(account, ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1000, &request) == NI_OK &&
               request == 0x1234567800000001ULL && sender.m_posts == 1 && !sender.m_body.empty();
        // 已有等待时不允许换绑；取消后下一次预留仍使用新原号。
        good = good && accountClientBindSender(account, nullptr) == NI_INVALID_STATE &&
               accountClientCancel(account, request) == ACCOUNT_OK;
        sender.m_prepareResult = NI_LIMIT_EXCEEDED;
        good = good && accountClientRequest(account, ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1000, &request) == NI_LIMIT_EXCEEDED &&
               sender.m_posts == 1 && sender.m_cancels == 1;
        sender.m_prepareResult = NI_OK;
        sender.m_postResult = NI_LIMIT_EXCEEDED;
        good = good && accountClientRequest(account, ACCOUNT_QUERY_CHANNELS, nullptr, 0, 1000, &request) == NI_LIMIT_EXCEEDED &&
               sender.m_posts == 2 && sender.m_cancels == 2 && sender.m_begins == 3 && sender.m_prepared == 3;
        good = good && accountClientBindSender(account, nullptr) == NI_OK && !sender.m_bad;
    }
    catch (...)
    {
        accountClientDestroy(account);
        throw;
    }
    accountClientDestroy(account);
    if (!sender.m_body.empty())
    {
        NetInterface::wipe(sender.m_body.data(), static_cast<uint32_t>(sender.m_body.size()));
    }
    if (!good)
    {
        throw std::runtime_error("Account request binding, prepared, one post or failure cancellation mismatch");
    }
}