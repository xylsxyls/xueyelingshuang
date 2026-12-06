#pragma once
#include <CorrespondParam/CorrespondParamAPI.h>

// 服务宿主提供的短回调；非零请求取消，不阻塞、不抛异常。
typedef int32_t (*AccountCancellation)(void* context);

// 已提交的身份观察结果，不含token；仅服务宿主用于推送和撤销旧名额。
typedef struct AccountServiceEffect
{
    uint32_t slot;
    // 正产品表示单产品撤权；仅账户级安全撤权使用0
    uint32_t product;
    // 非零只撤销，不登记新的观察身份；slot/product同为0表示该用户全部产品
    uint32_t revokeOnly;
    char user[35];
    char generation[33];
    char previousGeneration[33];
} AccountServiceEffect;

// 提供商只在服务端可信适配中使用；subject/issuer来自官方验证，不信任客户端OpenID。
typedef struct AccountProviderIdentity
{
    char issuer[129];
    char subject[129];
    char unionIssuer[129];
    char unionSubject[129];
} AccountProviderIdentity;

typedef int32_t (*AccountSendSms)(void* context, const char* phone, const char* code, uint32_t expiresSeconds);
typedef int32_t (*AccountVerifyExternal)(void* context, uint32_t provider, uint32_t platform, const char* authorization,
                                         AccountProviderIdentity* identity);

// 服务实例顺序借用。空回调代表渠道关闭，不返回伪造验证码或未验证身份。
typedef struct AccountProviderOptions
{
    uint32_t structSize;
    uint32_t version;
    void* context;
    AccountSendSms sendSms;
    AccountVerifyExternal verifyExternal;
    uint32_t wechatEnabled;
    uint32_t qqEnabled;
} AccountProviderOptions;