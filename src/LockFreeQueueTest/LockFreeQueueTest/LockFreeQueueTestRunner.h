#pragma once
#include "LockFreeQueueTestTool.h"

/** Frozen-input, serial subprocess runner for the 49 registered cases and benchmark matrices. */
class LockFreeQueueTestRunner
{
public:
    /** Borrow options for one synchronous run
    @param [in] tool Options, valid until this runner is destroyed
    */
    explicit LockFreeQueueTestRunner(const LockFreeQueueTestTool& tool);

    /** Materialize and execute the requested matrix
    @param [in] command Valid host subcommand
    @return Zero on completion; failures throw to the outer reporting boundary
    */
    int32_t run(const std::string& command);

    /** Resolve the stable case registry
    @param [in] text all/instant/stress or comma-separated IDs/ranges
    @param [out] retired Optional flag for an explicit selection of the retired ID
    @return Unique ascending IDs; invalid selections throw
    */
    static std::set<int32_t> select(const std::string& text, bool* retired = nullptr);

    /** Identify cases executed by the core binary
    @param [in] id Stable case ID
    @return Whether the ID belongs to the 40-case core
    */
    static bool core(int32_t id);

    /** Identify the registered pressure cases
    @param [in] id Stable case ID
    @return Whether the case belongs to the 17-case pressure selection
    */
    static bool pressure(int32_t id);

    /** Parse a nonzero CPU mask without narrowing on a 32-bit host
    @param [in] text Unsigned decimal or hexadecimal mask
    @return Valid mask; malformed/overflowing values throw
    */
    static uint64_t cpuMask(const std::string& text);

private:
    /** 统计有用例编号的子进程，失败批次仍保留未执行原因，不参与性能汇总
    @param [in] reused 同一批次复核的既有回执标签
    @param [in] seconds 本次执行阶段总耗时，单位秒
    */
    void reportCases(const std::set<std::string>& reused, double seconds) const;

    /** Freeze a library revision and the unchanged workload sources
    @param [in] version Private input directory name
    @param [in] source Read-only library source directory
    */
    void snapshot(const std::string& version, const std::string& source);

    /** Preserve exact bytes and reject attempts to overwrite different evidence
    @param [in] path Destination strictly within this batch
    @param [in] bytes Complete intended content
    */
    void freeze(const std::string& path, const std::string& bytes);


    /** Register a private compiler script without executing it
    @param [in] arch Win32 or x64
    @param [in] configuration Debug or Release
    @param [in] version Isolated build-directory name
    @param [in] target Output stem or project-dll, project-lib, project-test
    @param [in] commands Compiler/linker argv arrays, each expected to exit zero
    */
    void build(const std::string& arch, const std::string& configuration, const std::string& version,
        const std::string& target, const std::vector<std::vector<std::string>>& commands);

    /** Select the preserved workload compiler settings
    @param [in] configuration Debug or Release
    @return VS2013 compiler executable and common flags
    */
    std::vector<std::string> flags(const std::string& configuration) const;

    /** Append one uniquely named command and its independent oracle
    @param [in] label Unique relative evidence path stem
    @param [in] command Executable and arguments
    @param [in] cwd Logical workload directory, enforced by generated scripts
    @param [in] meta Workload identity and expected outcome
    @param [in] timeout Positive deadline in seconds
    */
    void add(const std::string& label, const std::vector<std::string>& command, const std::string& cwd,
        const Json::Value& meta, int32_t timeout = 180);

    /** Materialize selected stable IDs, with instant checks before pressure checks
    */
    void functional();

    /** Materialize the preserved capacity and interface matrix for the current implementation
    */
    void performance();

    /** Materialize equal-priority producer/consumer progress scenarios
    */
    void scheduling();

    /** Materialize separate and simultaneous shared_ptr throughput scenarios
    */
    void sharedPtr();

    /** 读取测试与库工程使用的输入，实建工程时记录原路径和摘要
    @param [in] path 当前工作区内的绝对路径
    @return 未转换的原始文件内容
    */
    std::string projectInput(const std::string& path);

    /** 检查实际 MSBuild 入口读取的工作区内容仍与本批次开始时一致
    */
    void verifyProjects() const;

    /** Execute pending commands serially, preserving failures and validating each oracle
    @return False if cancelled, true when complete. Invalid results throw.
    */
    bool execute();

    /** Locate a private compiler output directory
    @param [in] arch Win32 or x64
    @param [in] version Frozen revision/call combination
    @return Absolute batch-local directory
    */
    std::string buildDirectory(const std::string& arch, const std::string& version) const;

    /** Locate a frozen workload/library file
    @param [in] version Frozen revision directory name
    @param [in] filename File name, or empty for the directory
    @return Absolute batch-local path
    */
    std::string input(const std::string& version, const std::string& filename) const;

    /** Validate and expand the platform option
    @param [in] fallback Default platform when omitted
    @return One or both Windows target architectures
    */
    std::vector<std::string> arches(const std::string& fallback = "both") const;

    /** Validate an explicit comma-separated selection
    @param [in] option CLI key
    @param [in] defaults Default comma-separated choices
    @param [in] allowed Complete set of allowed choices
    @return Requested choices without duplicates
    */
    std::vector<std::string> validatedList(const std::string& option, const std::string& defaults,
        const std::string& allowed) const;

private:
    // Borrowed synchronous options; never owned or modified
    const LockFreeQueueTestTool* m_tool;
    // Strict descendant of the QueueTest temporary root
    std::string m_batch;
    // Complete ordered command list, fixed before execution
    Json::Value m_plan;
    // 已登记的命令标签，拒绝重复任务，避免反复遍历计划
    std::set<std::string> m_labels;
    // 真实工程构建前后需复核的工作区文件及摘要
    std::map<std::string, std::string> m_projectInputs;
    // SHA256 identities of frozen source, scripts and binaries
    Json::Value m_hashes;
    // Completed command evidence, including retained failures
    Json::Value m_commands;
    // 生成计划期间为完整成功回执保留的剩余字节，含数组缩进与分隔符。
    size_t m_receiptBudget;
    // Original host affinity, restored on both success and failure
    uint64_t m_inheritedAffinity;
};