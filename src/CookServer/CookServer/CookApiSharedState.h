#pragma once
#include "CookAccountOwner.h"
#include "CookVideoUploadService.h"
#include <deque>
#include <map>
#include "CookMediaJobs.h"
#include "CookVideoPosterCache.h"
#include "HttpService/HttpServiceAPI.h"
#include <string>
#include <array>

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
    CookVideoPosterCache m_videoPosterCache;
    // 相同版本同一输出只生成一次，不同图片可并行
    CookMediaJobs<HttpResponse> m_posterJobs;
};
