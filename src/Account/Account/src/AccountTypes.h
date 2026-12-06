#pragma once
// 兼容原客户端包含路径；通信定义由公共协议层维护。
#include <CorrespondParam/CorrespondParamAPI.h>

// 借用调用方选定的NetSender；函数只提交请求，不负责协议、加密、压缩或连接选择。
typedef int32_t (*AccountSenderBegin)(void* context, uint32_t product, uint32_t operation,
    uint32_t timeoutMs, uint64_t* requestId);
typedef int32_t (*AccountSenderPost)(void* context, uint64_t requestId, const uint8_t* bytes, uint32_t size);
typedef int32_t (*AccountSenderCancel)(void* context, uint64_t requestId);
typedef int32_t (*AccountRequestPrepared)(void* context, uint64_t requestId, uint32_t operation);

typedef struct AccountSenderCallbacks
{
    // 完整结构大小及固定版本1。
    uint32_t structSize;
    uint32_t version;
    // 借用网络对象，必须存活至停止投递且全部请求/回调收敛。
    void* context;
    AccountSenderBegin begin;
    AccountSenderPost post;
    AccountSenderCancel cancel;
    // 在取得原号后、任何可能交付结果的提交之前登记调用方上下文；可空。
    void* preparedContext;
    AccountRequestPrepared prepared;
} AccountSenderCallbacks;