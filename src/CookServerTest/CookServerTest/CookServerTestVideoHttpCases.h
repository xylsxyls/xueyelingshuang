#pragma once
#include "CookServerTestMediaCases.h"

/** 验证授权控制仍在业务端，独立视频进程仅提供文件Range */
class CookServerTestVideoHttpCases
{
public:
    /** 使用本批测试账号及真实素材，不写正式资源 */
    static void run(CookServerTestHttpClient& client, const std::string& token, const std::string& videoId,
                    const CookServerTestMediaCases::RegisterFunction& registerCase);
};