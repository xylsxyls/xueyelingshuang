#pragma once
#include "HttpService/HttpServiceAPI.h"
#include <atomic>
#include <memory>
#include <string>

/** 媒体进程的语音JSON协议，不创建账号仓库、不访问数据库或网关 */
class CookVoiceApi
{
public:
    /** 调用实际本地语音服务；外部鉴权由CookServer完成
    @param [in] request 四个白名单语音POST请求之一
    @param [in] cancelled 本次取消信号，可空
    @param [in] baseUrl 仅旧HTTP诊断模式使用的回退基址
    @return 原有语音JSON响应；不开放HTTP业务路由
    */
    static std::string handle(const HttpRequest& request,
        const std::shared_ptr<std::atomic<bool>>& cancelled, const std::string& baseUrl = "", const std::string& grant = "");

private:
    /** 本次执行上下文，借用请求期间的取消对象
    @param [in] cancelled 取消信号
    @param [in] baseUrl 回退基址
    */
    CookVoiceApi(const std::shared_ptr<std::atomic<bool>>& cancelled, const std::string& baseUrl, const std::string& grant);

    /** 返回当前系统可选择音色的元数据
    @return 包含Kangkang可用性及失败原因的JSON
    */
    std::string capabilities();

    /** 准备当前排程的语音任务
    @param [in] request 已批准请求
    @return 状态及初始语音元数据
    */
    std::string buildVoicePrepareJson(const HttpRequest& request);

    /** 查询已准备语音
    @param [in] request 已批准请求
    @return 有界等待后的实际状态
    */
    std::string buildVoiceFetchJson(const HttpRequest& request);

    /** 合成或复用单条语音
    @param [in] request 已批准请求
    @return 实际合成结果
    */
    std::string buildVoiceTtsJson(const HttpRequest& request);

private:
    // 仅属于本次控制请求
    std::shared_ptr<std::atomic<bool>> m_requestCancelled;
    // 兼容诊断模式的回退地址，媒体模式不使用
    std::string m_baseUrl;
    // 来自已核验父RPC的有界元数据，不含账号秘密
    std::string m_mediaGrant;
};