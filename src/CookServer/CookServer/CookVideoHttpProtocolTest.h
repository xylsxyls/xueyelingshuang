#pragma once
#include "CookVideoHttpProtocol.h"

/** 仅注释main使用的接纳顺序探针，不实现Account授权或生产放行逻辑 */
class CookVideoHttpTestAuthority : public CookVideoHttpAuthority
{
public:
    /** 初始明确拒绝，不创建外部资源
    */
    CookVideoHttpTestAuthority();

    /** 记录本次借入值，按测试设置返回、异常或取消
    @param [in] capability 本次能力名
    @param [in] method 本次请求方法
    @param [in] descriptor 本地描述
    @param [in] path 标准化资源路径
    @param [in] version 不可变版本
    @return 只用于接纳关口测试的可控结果
    */
    virtual CookVideoHttpAdmission authorize(const std::string& capability, const std::string& method,
        const std::string& descriptor, const std::string& path, const std::string& version);

public:
    // 下一次测试结果，不能配置进生产入口
    CookVideoHttpAdmission m_result;
    // 明确抛异常的反例
    bool m_throw;
    // 成功或失败调用次数
    uint32_t m_calls;
    // 可空，仅当前测试调用期间借用的取消标记
    std::atomic<bool>* m_cancel;
    // 记录值都属于本模块测试对象
    std::string m_capability;
    // 最后一次方法
    std::string m_method;
    // 最后一次路径
    std::string m_path;
    // 最后一次版本
    std::string m_version;
    // 最后一次描述
    std::string m_descriptor;
};