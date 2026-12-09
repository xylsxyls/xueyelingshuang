#pragma once
#include "CookServerTestFeedCases.h"

/** 正方形封面真实上传和授权测试。 */
class CookServerTestCoverCases
{
public:
    /** 直接验证发布端使用的 JPEG 缓存容量和更新逻辑，成功返回 true。 */
    static bool verifyPosterCache();
    /** 注册62号用例。@param [in] client HTTP客户端 @param [in] registerCase 执行记录器 */
    static void Run(CookServerTestHttpClient& client, const CookServerTestFeedCases::RegisterFunction& registerCase);
};
