#include "CookApiService.h"
#include "CookServerHelper.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "Config.h"

CookApiService::CookApiService() :
m_state(new CookApiSharedState()),
m_gatewayActive(false),
m_gatewayFileOnly(false),
m_accountStore(m_state->m_accountStore),
m_videoUploadService(m_state->m_videoUploadService)
{
}

CookApiService::CookApiService(const std::shared_ptr<CookApiSharedState>& state) :
m_state(state),
m_gatewayActive(false),
m_gatewayFileOnly(false),
m_accountStore(state->m_accountStore),
m_videoUploadService(state->m_videoUploadService)
{
}

HttpResponse CookApiService::handle(const HttpRequest& request)
{
    CookApiService execution(m_state);
    return execution.handleCore(request);
}

HttpResponse CookApiService::handleGateway(const HttpRequest& request, const CookGatewayIdentity& identity, const std::string& nickname,
    std::string* fileSource, const std::shared_ptr<std::atomic<bool>>& cancelled)
{
    CookApiService execution(m_state);
    execution.m_requestCancelled = cancelled;
    return execution.handleVerified(request, identity, nickname, fileSource);
}

HttpResponse CookApiService::handleVerified(const HttpRequest& request, const CookGatewayIdentity& identity,
    const std::string& nickname, std::string* fileSource)
{
    if (fileSource)
    {
        fileSource->clear();
    }
    if (fileSource && (request.m_method != "GET" ||
                       (request.m_uri != "/api/videos/file" && request.m_uri != "/api/videos/segment" &&
                        request.m_uri != "/api/users/avatar" && request.m_uri != "/api/voice/audio" &&
                        request.m_uri != (g_config.m_videoPosterApiPath.empty() ? "/api/videos/poster" : g_config.m_videoPosterApiPath))))
    {
        return errorResponse("无效媒体资源", 400, "INVALID_MEDIA_RESOURCE");
    }
    if (identity.m_category == COOK_USER_INVALID && request.m_uri != "/api/health")
    {
        return errorResponse("非法用户，请登录", 401, "UNAUTHORIZED");
    }
    // 旧HTTP密码入口和本地token注销不能绕过统一账号服务器。
    if (request.m_uri == "/api/auth/register" || request.m_uri == "/api/auth/login" || request.m_uri == "/api/auth/logout")
    {
        return errorResponse("请使用统一Account接口", 400, "ACCOUNT_INTERFACE_REQUIRED");
    }
    std::string message;
    const bool mediaIdentityOnly = request.m_method == "GET" &&
        (request.m_uri == "/api/videos/playback" || request.m_uri == "/api/videos/processing" ||
         request.m_uri == (g_config.m_videoPosterApiPath.empty() ? "/api/videos/poster" : g_config.m_videoPosterApiPath));
    if (identity.m_category != COOK_USER_INVALID &&
        !m_accountStore.call([&](AccountStore& store) { return store.attachVerifiedIdentity(identity.m_userId, identity.m_login, nickname,
            mediaIdentityOnly ? nullptr : &m_gatewayProfile, message); }))
    {
        return errorResponse(message, 409, "IDENTITY_MIGRATION_REQUIRED");
    }
    m_gatewayIdentity = identity;
    m_gatewayActive = true;
    m_gatewayFileOnly = fileSource != nullptr;
    m_gatewayFileSource.clear();
    HttpResponse response = handleCore(request);
    if (fileSource && (response.m_statusCode == 200 || response.m_statusCode == 206))
    {
        *fileSource = CookServerHelper::textToJsonUtf8(m_gatewayFileSource);
    }
    if (response.m_contentType.find("application/json") != std::string::npos)
    {
        RapidJsonDocument document;
        if (document.parse(response.m_body) && document.isObject())
        {
            const char* category = identity.m_category == COOK_USER_VIP      ? "vip"
                                   : identity.m_category == COOK_USER_NORMAL ? "normal"
                                                                             : "invalid";
            const char* text = identity.m_category == COOK_USER_VIP      ? "VIP用户"
                               : identity.m_category == COOK_USER_NORMAL ? "普通用户"
                                                                         : "非法用户";
            document.addString("userCategory", category);
            CookServerHelper::addString(document, "userCategoryText", text);
            RapidJsonValue account = document.getValue("account");
            if (!account.getStringOrDefault("userId", "").empty())
            {
                account.addString("userCategory", category);
                CookServerHelper::addString(account, "userCategoryText", text);
                account.addString("vipUntil", CStringManager::toStringInt64(identity.m_vipUntil));
                account.addInt("vipLevel", identity.m_vipLevel);
                account.addString("serverUtc", CStringManager::toStringInt64(identity.m_serverUtc));
                document.addValue("account", account);
            }
            response.m_body = document.toString();
        }
    }
    return response;
}

bool CookApiService::exportLegacyCredentials(std::string& json, std::string& message)
{
    return m_accountStore.call([&](AccountStore& store) { return store.exportLegacyCredentials(json, message); });
}

bool CookApiService::reserveGatewayUpload(const std::string& userId, const std::string& uploadId, uint64_t total, std::string& path)
{
    if (!m_videoUploadService.reserveGatewayFile(userId, uploadId, total, path))
    {
        return false;
    }
    path = CookServerHelper::textToJsonUtf8(path);
    return true;
}

int32_t CookApiService::tryFinishGatewayUpload(const std::string& userId, const std::string& uploadId, uint64_t total, bool success)
{
    return m_videoUploadService.tryEndGatewayFile(userId, uploadId, total, success);
}

std::string CookApiService::mediaGrant() const
{
    if (!m_gatewayActive || m_gatewayIdentity.m_category == COOK_USER_INVALID || m_gatewayIdentity.m_product != 100) return "";
    RapidJsonDocument grant;
    grant.addInt("product", static_cast<int32_t>(m_gatewayIdentity.m_product));
    grant.addString("uid", m_gatewayIdentity.m_userId);
    grant.addString("generation", m_gatewayIdentity.m_generation);
    grant.addString("verified", std::to_string(m_gatewayIdentity.m_serverUtc));
    grant.addString("sessionExpires", std::to_string(m_gatewayIdentity.m_sessionExpires));
    grant.addInt("vipLevel", m_gatewayIdentity.m_vipLevel);
    grant.addString("vipUntil", std::to_string(m_gatewayIdentity.m_vipUntil));
    // 当前普通视频/语音不要求VIP；资源可见性由各业务接口另行核验。
    grant.addInt("requiredVip", 0);
    return grant.toString();
}
