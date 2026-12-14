#pragma once
#include <stdint.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#if defined(SEMAPHORE_TEST_HOST_LIBRARY) || (defined(__APPLE__) && TARGET_OS_IPHONE) || \
    (defined(__ANDROID__) && __ANDROID_API__ < 28)
// 由移动端宿主逐例启动；这些 SDK 或宿主入口无法通过重新启动自身来运行测试进程。
#define SEMAPHORE_TEST_EXTERNAL_LAUNCH
#endif
#include <iosfwd>
#include <string>
#include <vector>

/** 独立于退出码的子进程观测，避免将执行器错误误判成预期失败
*/
enum class SemaphoreChildOutcome
{
    // 无法启动、观测或收尾，不能采信子项结果
    Facility,
    // 独占创建日志时已存在同名文件，未启动
    ExistingLog,
    // 已按时结束并完成资源回收，退出码由子进程提供
    Exited,
    // 观察到超时并强制结束，已回收直接子进程
    Stopped,
    // 预算耗尽时观察到子进程已自行退出，未证实强制终止
    Late
};

/** 无法确认直接子进程或进程组收尾时，携带原进程号通知批次入口停止
*/
struct SemaphoreChildCleanupFailure
{
    // 只用于诊断，不可在失去进程归属后据此再次终止进程
    uint32_t m_pid;
};

/** 同一时点每个路径只读一次。独立进程各自取证，批次与所属入口共用起始值。
*/
struct SemaphoreTestImage
{
public:
    // 可能内嵌 Semaphore 的实际文件
    std::string m_library;
    // 库的文件摘要
    std::string m_libraryHash;
    // 可能内嵌 PlatformTest 的实际文件
    std::string m_platform;
    // 测试平台库的文件摘要
    std::string m_platformHash;
    // 包含用例实现的程序或宿主模块
    std::string m_program;
    // 预期的测试程序摘要
    std::string m_binary;

public:
    /** 读取当前三个模块的路径和内容，失败交由入口报告
    */
    SemaphoreTestImage();
};

/** 测试专用独立进程执行器，超时只终止本次创建且仍持有身份的子进程
*/
class SemaphoreTestProcess
{
public:
    /** 取得测试程序的绝对路径，宿主库模式返回测试入口所在模块的规范路径
    @return 当前程序路径，无法取得时抛出异常交给主入口记录
    */
    static std::string executable();

    /** 查询实际加载的代码所属文件；静态链接返回程序，动态链接返回库
    @param [in] platform 为真查询 PlatformTest，否则查询 Semaphore
    @return 模块完整路径；无法确认时抛异常，不能默认为已验证
    */
    static std::string library(bool platform = false);

    /** 生成独立 IPC 对端的库身份参数，包含被测库、测试依赖及程序本身
    @return 三个镜像的摘要，不能读取时抛异常
    */
    static std::string peerIdentity();

    /** 将本机文件API使用的路径转换为报告中的UTF-8文本
    @param [in] path 运行时使用的文件路径
    @return 可写入报告的UTF-8路径，转换失败抛出异常
    */
    static std::string reportPath(const std::string& path);

    /** 独占创建空报告，防止并发批次或不可读的既有文件被覆盖
    @param [in] path 新文件路径，父目录已存在
    @return 本调用成功创建且关闭了文件才返回true
    */
    static bool reserveReport(const std::string& path);

    /** 观察子进程状态后独立判定剩余预算，供执行器与边界自检共用
    @param [in] ended 是否已观察到子进程退出
    @param [in] remaining 观察完成时的剩余毫秒，允许为负
    @return 负数表示超时，零表示已按时退出，正数为下次观察前可休眠的纳秒
    */
    static int32_t pollDelay(bool ended, double remaining);

#if !defined(_WIN32) && !defined(SEMAPHORE_TEST_EXTERNAL_LAUNCH)
    /** 限时回收已终止或收到终止请求的直接子进程
    @param [in] child 当前调用方仍持有的子进程号
    @return 系统退出状态，无法确认时抛出 SemaphoreChildCleanupFailure
    */
    static int32_t reapChild(int32_t child);
#endif

    /** 执行子进程并将标准输出及错误写入独立文件
    @param [in] executable 程序绝对路径，不含NUL
    @param [in] arguments 各个参数，不能含NUL
    @param [in] log 非空且不含NUL的新日志路径；父目录须存在，不覆盖已有报告
    @param [in] timeout 从启动准备到观察结束的总预算毫秒，清理时间另计
    @param [out] started 可空。由系统确认子进程已开始执行时置真，启动前失败保持假
    @param [out] processId 可选进程号，未创建为0。已创建但未恢复执行的挂起进程也有进程号
    @param [in,out] progress 可选批次汇总流，记录计划、实际进程号及可取得的退出码或信号
    @param [in] round 传入汇总流时的测试轮次，从1开始
    @param [in] nestedLeaf POSIX嵌套自检的无后代子项沿用外层进程组，内层只回收自己的直接子进程
    @param [out] outcome 可选真实退出或设施状态，失败反例须同时核对退出码和状态
    @return 程序退出码，124超时，125执行器或清理失败。无法确认收尾时抛出 SemaphoreChildCleanupFailure
    */
    static int32_t run(const std::string& executable, const std::vector<std::string>& arguments, const std::string& log,
        uint32_t timeout, bool* started = nullptr, bool nestedLeaf = false,
        std::ostream* progress = nullptr, int32_t round = 1, uint32_t* processId = nullptr,
        SemaphoreChildOutcome* outcome = nullptr);

    /** 逐块计算文件 SHA256，Android 包内模块由调用方传入 APK 文件路径
    @param [in] path 输入文件完整路径
    @return 64个十六进制字符；文件打开或读取失败时抛出异常
    */
    static std::string hash(const std::string& path);

    /** 创建一层输出目录，父目录必须已存在
    @param [in] path 本批新目录，已有目录允许但已有文件不得覆盖
    @param [in] exclusive 为真时拒绝已有目录，防止负例复用上轮结果
    @return 创建成功或允许使用已有目录
    */
    static bool makeDirectory(const std::string& path, bool exclusive = false);

    /** 取得单调时钟
    @return 毫秒
    */
    static double now();
};