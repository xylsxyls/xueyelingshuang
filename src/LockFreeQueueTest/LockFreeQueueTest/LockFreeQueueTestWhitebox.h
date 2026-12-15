#pragma once
#include "LockFreeQueueTestTool.h"

/** Exact, reversible source instrumentation. Only test-owned temporary copies are writable. */
class LockFreeQueueTestWhitebox
{
public:
    /** Remove test conditionals while retaining the production branch
    @param [in] text LF source text with test-only conditionals
    @return Production text; unclosed conditionals throw
    */
    static std::string strip(const std::string& text);

    /** Validate all patches before writing any generated source
    @param [in] tool Checkout paths and configuration
    @param [in] source Read-only source directory
    @param [in] output Strict descendant of the private QueueTest temporary root
    @param [out] files 提供时仅返回内存中的文件名和内容，由调用方冻结，不改写目标目录
    @return SHA256 manifest; nonreversible, stale or missing contexts throw
    */
    static Json::Value prepare(const LockFreeQueueTestTool& tool, const std::string& source, const std::string& output,
        std::map<std::string, std::string>* files = nullptr);
};