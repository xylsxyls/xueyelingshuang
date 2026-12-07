#include "CookServerTestVideoHttpCases.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "CStringManager/CStringManagerAPI.h"

void CookServerTestVideoHttpCases::run(CookServerTestHttpClient& client, const std::string& token, const std::string& videoId,
    const CookServerTestMediaCases::RegisterFunction& registerCase)
{
    client.setDefaultToken(token);
    registerCase("兼容HTTP本地账号不能签发统一账号媒体地址", [&](std::string& message, int32_t& statusCode) -> bool
    {
        const std::string path = "/api/videos/playback?videoId=" + CStringManager::UrlEncode(videoId);
        CookServerTestHttpResponse response;
        std::map<std::string, std::string> invalid;
        invalid["Authorization"] = "Bearer invalid_video_ticket_test";
        client.get(path, invalid, response);
        if (response.m_statusCode != 401) { message = "unauthorized playback accepted"; return false; }
        client.get(path, response);
        statusCode = response.m_statusCode;
        RapidJsonDocument body;
        if (!response.m_networkOk || !body.parse(response.m_body) || !body.getStringOrDefault("url", "").empty())
        { message = "legacy identity exposed a capability"; return false; }
        // Encoding may still be pending; neither state grants a usable URL.
        if (statusCode == 503 && !body.getBoolOrDefault("ok", true)) return true;
        if (statusCode == 200 && !body.getBoolOrDefault("ready", true)) return true;
        message = "legacy identity must not impersonate an online Account proof";
        return false;
    });
    registerCase("媒体处理查询仅给出状态不提前泄露地址", [&](std::string& message, int32_t& statusCode) -> bool
    {
        CookServerTestHttpResponse response;
        client.get("/api/videos/processing?videoId=" + CStringManager::UrlEncode(videoId), response);
        statusCode = response.m_statusCode;
        RapidJsonDocument body;
        if (!response.m_networkOk || statusCode != 200 || !body.parse(response.m_body) ||
            !body.getBoolOrDefault("ok", false) || body.getStringOrDefault("processingState", "").empty() ||
            !body.getStringOrDefault("url", "").empty())
        { message = "invalid processing state or partial capability exposed"; return false; }
        return true;
    });
}