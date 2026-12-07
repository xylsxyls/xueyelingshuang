#include "CookVoiceApi.h"
#include "CookVoiceService.h"
#include "CookMediaTickets.h"
#include "CookHelper.h"
#include "CookServerHelper.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <map>

CookVoiceApi::CookVoiceApi(const std::shared_ptr<std::atomic<bool>>& cancelled, const std::string& baseUrl, const std::string& grant) :
m_requestCancelled(cancelled), m_baseUrl(baseUrl), m_mediaGrant(grant)
{
}

std::string CookVoiceApi::handle(const HttpRequest& request,
    const std::shared_ptr<std::atomic<bool>>& cancelled, const std::string& baseUrl, const std::string& grant)
{
    CookVoiceApi execution(cancelled, baseUrl, grant);
    if (request.m_method == "POST")
    {
        if (request.m_uri == "/api/voice/capabilities")
        {
            return execution.capabilities();
        }
        if (g_config.m_videoHttpEnabled && grant.empty() && (request.m_uri == "/api/voice/tts" ||
            request.m_uri == "/api/voice/prepare" || request.m_uri == "/api/voice/fetch"))
        {
            RapidJsonDocument denied;
            denied.addBool("ok", false);
            denied.addString("errorCode", "MEDIA_AUTH_REQUIRED");
            CookServerHelper::addString(denied, "message", "请通过网关登录后获取语音");
            return denied.toString();
        }
        if (request.m_uri == "/api/voice/tts" || request.m_uri == "/api/voice/prepare")
        {
            RapidJsonDocument body;
            std::string message;
            if (body.parse(request.m_body) && body.isObject() &&
                CookHelper::lowerAscii(body.getStringOrDefault("gender", "female")) == "male" &&
                !CookVoiceService::instance().supportsGender("male", message))
            {
                RapidJsonDocument result;
                result.addBool("ok", false);
                result.addString("errorCode", "VOICE_UNAVAILABLE");
                CookServerHelper::addString(result, "message", message);
                result.addString("provider", g_config.m_voiceTtsProvider);
                result.addString("format", "wav");
                result.addBool("maleAvailable", false);
                return result.toString();
            }
        }
        if (request.m_uri == "/api/voice/tts")
        {
            return execution.buildVoiceTtsJson(request);
        }
        if (request.m_uri == "/api/voice/prepare")
        {
            return execution.buildVoicePrepareJson(request);
        }
        if (request.m_uri == "/api/voice/fetch")
        {
            return execution.buildVoiceFetchJson(request);
        }
    }
    return "{\"ok\":false,\"message\":\"invalid voice control operation\"}";
}

std::string CookVoiceApi::capabilities()
{
    std::string femaleMessage;
    std::string maleMessage;
    RapidJsonDocument result;
    result.addBool("ok", true);
    result.addBool("requiresAccountGrant", g_config.m_videoHttpEnabled);
    result.addString("provider", g_config.m_voiceTtsProvider);
    result.addBool("femaleAvailable", CookVoiceService::instance().supportsGender("female", femaleMessage));
    result.addBool("maleAvailable", CookVoiceService::instance().supportsGender("male", maleMessage));
    result.addString("maleVoice", "Kangkang");
    CookServerHelper::addString(result, "maleMessage", maleMessage);
    CookServerHelper::addString(result, "femaleMessage", femaleMessage);
    return result.toString();
}

std::string CookVoiceApi::buildVoicePrepareJson(const HttpRequest& request)
{
	std::chrono::high_resolution_clock::time_point beginTime = CSystem::GetHighTickCount();
	RapidJsonDocument body;
	RapidJsonDocument document;
	document.setObject();
	if ((!body.parse(request.m_body) || !body.isObject()))
	{
		document.addBool("ok", false);
		CookServerHelper::addString(document, "message", "请求体不是合法JSON");
		return document.toString();
	}

	std::string planId = body.getStringOrDefault("planId", "");
	std::string gender = body.getStringOrDefault("gender", "female");
	std::vector<std::string> texts = body.getStringArrayOrEmpty("texts");
	int32_t requiredCount = body.getIntOrDefault("requiredCount", 0);
	bool includeRequiredAudio = body.getBoolOrDefault("includeRequiredAudio", false);
	int32_t requiredAudioWaitMilliseconds = body.getIntOrDefault("requiredAudioWaitMilliseconds", g_config.m_voiceFetchWaitMilliseconds);
	if (requiredAudioWaitMilliseconds < 0)
	{
		requiredAudioWaitMilliseconds = 0;
	}
	if (g_config.m_voiceFetchWaitMilliseconds > 0 && requiredAudioWaitMilliseconds > g_config.m_voiceFetchWaitMilliseconds)
	{
		requiredAudioWaitMilliseconds = g_config.m_voiceFetchWaitMilliseconds;
	}
	CookVoicePrepareResult prepare = CookVoiceService::instance().prepareVoices(planId, texts, gender, requiredCount);

	std::map<std::string, CookVoiceFetchResult> requiredAudioMap;
	int32_t requiredAudioReadyCount = 0;
	if (includeRequiredAudio && prepare.m_ok && requiredAudioWaitMilliseconds > 0)
	{
		std::chrono::high_resolution_clock::time_point audioBeginTime = CSystem::GetHighTickCount();
		for (size_t i = 0; i < prepare.m_requiredVoiceIds.size() &&
            !(m_requestCancelled && m_requestCancelled->load()); ++i)
		{
			int32_t elapsedMilliseconds = CSystem::GetHighTickCountMilliRunTime(audioBeginTime);
			int32_t remainMilliseconds = requiredAudioWaitMilliseconds - elapsedMilliseconds;
			if (remainMilliseconds < 0)
			{
				remainMilliseconds = 0;
			}
			CookVoiceFetchResult fetch = CookVoiceService::instance().fetchPreparedVoice(
                prepare.m_requiredVoiceIds[i], remainMilliseconds, m_requestCancelled.get());
			if (fetch.m_ready)
			{
				++requiredAudioReadyCount;
			}
			requiredAudioMap[prepare.m_requiredVoiceIds[i]] = fetch;
		}
	}

	document.addBool("ok", prepare.m_ok);
	CookServerHelper::addString(document, "message", prepare.m_message);
	CookServerHelper::addString(document, "planId", prepare.m_planId);
	CookServerHelper::addString(document, "gender", prepare.m_gender);
	CookServerHelper::addInt(document, "requiredCount", prepare.m_requiredCount);
	CookServerHelper::addBool(document, "requiredAudioIncluded", includeRequiredAudio);
	CookServerHelper::addInt(document, "requiredAudioReadyCount", requiredAudioReadyCount);
	CookServerHelper::addInt(document, "requiredAudioWaitMilliseconds", requiredAudioWaitMilliseconds);
	CookServerHelper::addInt(document, "workerThreadCount", prepare.m_workerThreadCount);
	CookServerHelper::addInt(document, "clientConcurrency", g_config.m_voiceClientConcurrency);
	CookServerHelper::addInt(document, "fetchWaitMilliseconds", g_config.m_voiceFetchWaitMilliseconds);
	CookServerHelper::addInt(document, "fetchMaxAttempts", g_config.m_voiceFetchMaxAttempts);

	RapidJsonValue items;
	items.setArray();
	items.reserve(prepare.m_items.size());
	for (size_t i = 0; i < prepare.m_items.size(); ++i)
	{
		RapidJsonValue item;
		item.setObject();
		CookServerHelper::addString(item, "voiceId", prepare.m_items[i].m_voiceId);
		CookServerHelper::addString(item, "text", prepare.m_items[i].m_text);
		CookServerHelper::addBool(item, "required", prepare.m_items[i].m_required);
		CookServerHelper::addInt(item, "order", prepare.m_items[i].m_order);
		std::map<std::string, CookVoiceFetchResult>::const_iterator fetchIt = requiredAudioMap.find(prepare.m_items[i].m_voiceId);
		CookServerHelper::addString(item, "status", fetchIt != requiredAudioMap.end() ? fetchIt->second.m_status : prepare.m_items[i].m_status);
		if (fetchIt != requiredAudioMap.end())
		{
			const CookVoiceFetchResult& fetch = fetchIt->second;
			CookServerHelper::addBool(item, "ready", fetch.m_ready);
			CookServerHelper::addString(item, "message", fetch.m_message);
			if (fetch.m_ready)
			{
				const CookVoiceTtsResult& result = fetch.m_tts;
				CookServerHelper::addString(item, "provider", result.m_provider.empty() ? g_config.m_voiceTtsProvider : result.m_provider);
				CookServerHelper::addString(item, "format", result.m_format);
				CookServerHelper::addString(item, "contentType", result.m_contentType);
				CookServerHelper::addBool(item, "cacheHit", result.m_cacheHit);
				CookServerHelper::addInt(item, "audioBytes", result.m_audioBytes);
				CookServerHelper::addString(item, "audioKey", result.m_audioKey);
                std::string audioUrl = CookMediaTickets::audioUrl(result.m_filePath, result.m_audioKey, result.m_format, m_mediaGrant);
                if (audioUrl.empty() && g_config.m_videoHttpEnabled)
                {
                    item.addBool("ready", false);
                    item.addString("status", "failed");
                    CookServerHelper::addString(item, "message", "语音HTTP地址暂不可用，请稍后重试");
                    --requiredAudioReadyCount;
                }
                else if (audioUrl.empty())
                {
                    audioUrl = m_baseUrl + g_config.m_voiceAudioApiPath + "?key=" + result.m_audioKey;
                }
                CookServerHelper::addString(item, "audioUrl", audioUrl);
			}
		}
		items.pushValue(item);
	}
	document.addValue("items", items);
    document.addInt("requiredAudioReadyCount", requiredAudioReadyCount);

	RapidJsonValue requiredIds;
	requiredIds.setArray();
	requiredIds.reserve(prepare.m_requiredVoiceIds.size());
	for (size_t i = 0; i < prepare.m_requiredVoiceIds.size(); ++i)
	{
		CookServerHelper::pushString(requiredIds, prepare.m_requiredVoiceIds[i]);
	}
	document.addValue("requiredVoiceIds", requiredIds);

	RapidJsonValue backgroundIds;
	backgroundIds.setArray();
	backgroundIds.reserve(prepare.m_backgroundVoiceIds.size());
	for (size_t i = 0; i < prepare.m_backgroundVoiceIds.size(); ++i)
	{
		CookServerHelper::pushString(backgroundIds, prepare.m_backgroundVoiceIds[i]);
	}
	document.addValue("backgroundVoiceIds", backgroundIds);

	LOGINFO("CookApiService voice prepare planId=%s total=%d required=%d includeRequiredAudio=%d requiredAudioReady=%d requiredAudioWaitMs=%d costMs=%d",
	        prepare.m_planId.c_str(),
	        static_cast<int32_t>(prepare.m_items.size()),
	        static_cast<int32_t>(prepare.m_requiredVoiceIds.size()),
	        includeRequiredAudio ? 1 : 0,
	        requiredAudioReadyCount,
	        requiredAudioWaitMilliseconds,
	        CSystem::GetHighTickCountMilliRunTime(beginTime));
	return document.toString();
}

std::string CookVoiceApi::buildVoiceFetchJson(const HttpRequest& request)
{
	std::chrono::high_resolution_clock::time_point beginTime = CSystem::GetHighTickCount();
	RapidJsonDocument body;
	RapidJsonDocument document;
	document.setObject();
	if ((!body.parse(request.m_body) || !body.isObject()))
	{
		document.addBool("ok", false);
		CookServerHelper::addString(document, "errorCode", "INVALID_JSON");
		CookServerHelper::addString(document, "message", "请求体不是合法JSON");
		return document.toString();
	}

	std::string voiceId = body.getStringOrDefault("voiceId", "");
	bool inlineAudio = body.getBoolOrDefault("inlineAudio", false);
	int32_t waitMilliseconds = body.getIntOrDefault("waitMilliseconds", g_config.m_voiceFetchWaitMilliseconds);
	if (waitMilliseconds < 0)
	{
		waitMilliseconds = 0;
	}
	if (g_config.m_voiceFetchWaitMilliseconds > 0 && waitMilliseconds > g_config.m_voiceFetchWaitMilliseconds)
	{
		waitMilliseconds = g_config.m_voiceFetchWaitMilliseconds;
	}
	CookVoiceFetchResult fetch = CookVoiceService::instance().fetchPreparedVoice(voiceId, waitMilliseconds, m_requestCancelled.get());
	bool failed = fetch.m_status == "failed";
	document.addBool("ok", !failed);
	document.addBool("ready", fetch.m_ready);
	CookServerHelper::addString(document, "status", fetch.m_status);
	CookServerHelper::addString(document, "voiceId", fetch.m_voiceId);
	CookServerHelper::addString(document, "text", fetch.m_text);
	CookServerHelper::addString(document, "message", fetch.m_ready ? "ok" : fetch.m_message);
	if (!fetch.m_ready)
	{
		CookServerHelper::addString(document, "errorCode", failed ? "VOICE_FAILED" : "VOICE_PENDING");
		LOGINFO("CookApiService voice fetch pending voiceId=%s status=%s waitMs=%d costMs=%d",
		        voiceId.c_str(),
		        fetch.m_status.c_str(),
		        waitMilliseconds,
		        CSystem::GetHighTickCountMilliRunTime(beginTime));
		return document.toString();
	}

	CookVoiceTtsResult result = fetch.m_tts;
	CookServerHelper::addString(document, "provider", result.m_provider.empty() ? g_config.m_voiceTtsProvider : result.m_provider);
	CookServerHelper::addString(document, "format", result.m_format);
	CookServerHelper::addString(document, "contentType", result.m_contentType);
	CookServerHelper::addBool(document, "cacheHit", result.m_cacheHit);
	CookServerHelper::addInt(document, "audioBytes", result.m_audioBytes);
    std::string audioUrl = CookMediaTickets::audioUrl(result.m_filePath, result.m_audioKey, result.m_format, m_mediaGrant);
    if (audioUrl.empty() && g_config.m_videoHttpEnabled)
    {
        document.addBool("ok", false);
        document.addBool("ready", false);
        document.addString("errorCode", "VOICE_HTTP_UNAVAILABLE");
        CookServerHelper::addString(document, "message", "语音HTTP地址暂不可用，请稍后重试");
        return document.toString();
    }
    if (audioUrl.empty()) audioUrl = m_baseUrl + g_config.m_voiceAudioApiPath + "?key=" + result.m_audioKey;
	CookServerHelper::addString(document, "audioKey", result.m_audioKey);
	CookServerHelper::addString(document, "audioUrl", audioUrl);
	if (inlineAudio && g_config.m_voiceInlineAudioMaxBytes > 0 && result.m_audioBytes > 0 && result.m_audioBytes <= g_config.m_voiceInlineAudioMaxBytes)
	{
		std::string audioData = CSystem::readFile(result.m_filePath);
		if (!audioData.empty())
		{
			CookServerHelper::addString(document, "audioBase64", CookHelper::base64Encode(audioData));
			CookServerHelper::addBool(document, "audioInline", true);
		}
	}
	LOGINFO("CookApiService voice fetch ready voiceId=%s audioKey=%s inline=%d costMs=%d",
	        voiceId.c_str(),
	        result.m_audioKey.c_str(),
	        inlineAudio ? 1 : 0,
	        CSystem::GetHighTickCountMilliRunTime(beginTime));
	return document.toString();
}

std::string CookVoiceApi::buildVoiceTtsJson(const HttpRequest& request)
{
	std::chrono::high_resolution_clock::time_point beginTime = CSystem::GetHighTickCount();
	RapidJsonDocument body;
	RapidJsonDocument document;
	document.setObject();
	if ((!body.parse(request.m_body) || !body.isObject()))
	{
		document.addBool("ok", false);
		CookServerHelper::addString(document, "message", "请求体不是合法JSON");
		LOGWARNING("CookApiService voice tts failed reason=invalid_json bodyBytes=%d costMs=%d",
		           static_cast<int32_t>(request.m_body.size()),
		           CSystem::GetHighTickCountMilliRunTime(beginTime));
		return document.toString();
	}

	std::string text = body.getStringOrDefault("text", "");
	std::string gender = body.getStringOrDefault("gender", "female");
	bool inlineAudio = body.getBoolOrDefault("inlineAudio", false);
	LOGINFO("CookApiService voice tts begin gender=%s textBytes=%d bodyBytes=%d",
	        gender.c_str(),
	        static_cast<int32_t>(text.size()),
	        static_cast<int32_t>(request.m_body.size()));
	CookVoiceTtsResult result = CookVoiceService::instance().synthesize(text, gender, m_requestCancelled);
	document.addBool("ok", result.m_ok);
	CookServerHelper::addString(document, "message", result.m_message);
	CookServerHelper::addString(document, "provider", result.m_provider.empty() ? g_config.m_voiceTtsProvider : result.m_provider);
	CookServerHelper::addString(document, "format", result.m_format);
	CookServerHelper::addString(document, "contentType", result.m_contentType);
	CookServerHelper::addBool(document, "cacheHit", result.m_cacheHit);
	CookServerHelper::addInt(document, "audioBytes", result.m_audioBytes);
	if (result.m_ok)
	{
        std::string audioUrl = CookMediaTickets::audioUrl(result.m_filePath, result.m_audioKey, result.m_format, m_mediaGrant);
        if (audioUrl.empty() && g_config.m_videoHttpEnabled)
        {
            document.addBool("ok", false);
            document.addString("errorCode", "VOICE_HTTP_UNAVAILABLE");
            CookServerHelper::addString(document, "message", "语音HTTP地址暂不可用，请稍后重试");
            return document.toString();
        }
        if (audioUrl.empty()) audioUrl = m_baseUrl + g_config.m_voiceAudioApiPath + "?key=" + result.m_audioKey;
		CookServerHelper::addString(document, "audioKey", result.m_audioKey);
		CookServerHelper::addString(document, "audioUrl", audioUrl);
		if (inlineAudio && g_config.m_voiceInlineAudioMaxBytes > 0 && result.m_audioBytes > 0 && result.m_audioBytes <= g_config.m_voiceInlineAudioMaxBytes)
		{
			std::string audioData = CSystem::readFile(result.m_filePath);
			if (!audioData.empty())
			{
				CookServerHelper::addString(document, "audioBase64", CookHelper::base64Encode(audioData));
				CookServerHelper::addBool(document, "audioInline", true);
				LOGINFO("CookApiService voice tts inline audio audioBytes=%d audioKey=%s",
				        result.m_audioBytes,
				        result.m_audioKey.c_str());
			}
		}
	}
	if (result.m_ok)
	{
		LOGINFO("CookApiService voice tts success provider=%s gender=%s cacheHit=%d audioBytes=%d audioKey=%s costMs=%d",
		        result.m_provider.c_str(),
		        gender.c_str(),
		        result.m_cacheHit ? 1 : 0,
		        result.m_audioBytes,
		        result.m_audioKey.c_str(),
		        CSystem::GetHighTickCountMilliRunTime(beginTime));
	}
	else
	{
		LOGWARNING("CookApiService voice tts failed provider=%s gender=%s message=%s textBytes=%d costMs=%d",
		           result.m_provider.c_str(),
		           gender.c_str(),
		           result.m_message.c_str(),
		           static_cast<int32_t>(text.size()),
		           CSystem::GetHighTickCountMilliRunTime(beginTime));
	}
	return document.toString();
}
