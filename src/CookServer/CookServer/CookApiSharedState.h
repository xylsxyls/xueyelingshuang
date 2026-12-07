#pragma once
#include "CookAccountOwner.h"
#include "CookVideoUploadService.h"
#include <deque>
#include <map>
#include "CookMediaJobs.h"
#include "HttpService/HttpServiceAPI.h"
#include <string>
#include <array>

/** 已生成封面的小型内存缓存条目，缓存线程持有 */
struct CookVideoPosterCacheEntry
{
    // 图片二进制
    std::string m_body;
    // 图片内容类型
    std::string m_contentType;
};

/** 服务实例持有的共享业务资源；请求身份不进入本对象 */
struct CookApiSharedState
{
    // 账户、交易和菜谱状态由仓库线程持有
    CookAccountOwner m_accountStore;
    // 上传预留和提交由上传工作线程维护
    CookVideoUploadService m_videoUploadService;
    // 仅在兼容接口启用的内存缓存执行者
    CookTaskOwner m_posterOwner;
    // 视频ID到已生成图片
    std::map<std::string, CookVideoPosterCacheEntry> m_videoPosterCache;
    // 缓存淘汰顺序
    std::deque<std::string> m_videoPosterCacheOrder;
    // 相同版本同一输出只生成一次，不同图片可并行
    CookMediaJobs<HttpResponse> m_posterJobs;
};