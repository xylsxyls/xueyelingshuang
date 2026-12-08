#pragma once
// 文件末尾收录测试入口、用例预期和历次验证记录。
#include "TestConfig.h"
#include "TestCaseRegistry.h"
#include "TestJob.h"
#include "ui_LumaPlayerTest.h"
#include "QtControls/MainWindow.h"
#include <QProcess>
#include <QTimer>
#include <QElapsedTimer>
#include <QJsonArray>
#include <vector>
#include <memory>

class TestCommandTask;
class QLabel;
class QCheckBox;
class QLineEdit;
class QProgressBar;
class QPlainTextEdit;
class QPushButton;
class PushButton;

/** 独立运行测试调度窗口，子进程隔离异常，报告持续落盘
*/
class LumaPlayerTest : public MainWindow
{
    Q_OBJECT
public:
    /** 初始化进度窗口与本轮参数
    @param [in] root 报告根目录
    @param [in] media 真实媒体
    @param [in] fixture 规则媒体
    @param [in] selfCheck true仅验证测试调度器
    */
    LumaPlayerTest(const QString& root, const QString& media, const QString& fixture, bool selfCheck = false);

    /** 队列启动，不阻塞构造
    */
    void start();

    /** 事件循环退出后按管理器ID回收有限命令线程
    */
    virtual ~LumaPlayerTest();

signals:
    /** 后台命令结果经队列返回，Qt对象不跨线程操作
    @param [in] mode 测试运行模式
    @param [in] selected 选择执行的稳定用例ID列表
    @param [in] skipped 未执行的稳定用例ID列表
    @param [in] error 可为空的诊断输出缓冲区或对象
    @param [in] media 媒体路径
    @param [in] fixture 自产素材路径，调用期间有效
    */
    void commandReady(const QString& mode, const QStringList& selected, const QStringList& skipped, const QString& error, const QString& media, const QString& fixture);

public:
    /** 从按钮或命令行选择同一执行路径
    @param [in] mode specified/instant/pressure/all
    @param [in] ids 指定ID文本
    */
    void beginRun(const QString& mode, const QString& ids);

protected:
    /** 运行时阻止误关，完成后允许退出
    @param [in] event Qt关闭事件
    */
    virtual void closeEvent(QCloseEvent* event);

private slots:
    /** 启动下一子进程或发布完成报告
    */
    void next();

    /** 检查超时、启动压力的就绪及正常退出
    */
    void tick();

    /** 接收真实退出结果
    @param [in] code 子进程退出码
    @param [in] status 正常退出或崩溃
    */
    void finished(int code, QProcess::ExitStatus status);

    /** 启动失败时形成失败记录
    @param [in] error QProcess错误
    */
    void processError(QProcess::ProcessError error);

private:
    /** 组合测试窗口的原生主题按钮，业务动作由调用方连接
    @param [in] text 按钮文字
    @param [in] parent 持有控件的Qt父对象
    @return 父对象持有的QtControls按钮
    */
    static PushButton* createButton(const QString& text, QWidget* parent);

    /** 通过DialogManager显示测试状态或路径错误
    @param [in] message 提示内容
    */
    void showInformation(const QString& message);

    /** 命令结果到达GUI后执行非阻塞进程状态机
    @param [in] mode 测试方式或stop
    @param [in] ids 数字选择
    @param [in] selected 选择执行的稳定用例ID列表
    @param [in] skipped 未执行的稳定用例ID列表
    @param [in] error 可为空的诊断输出缓冲区或对象
    @param [in] media 媒体路径
    @param [in] fixture 自产素材路径，调用期间有效
    */
    void executeCommand(const QString& mode, const QStringList& selected, const QStringList& skipped, const QString& error, const QString& media, const QString& fixture);

    /** 校验路径，缺失时提示用户选择
    @return true表示路径完整
    */
    bool validatePaths();

    /** 选择被测程序目录
    @param [in] debug 是否选择Debug
    */
    void choosePath(bool debug);

    /** 按批次状态更新路径控件
    */
    void updatePathControls();

    /** 原子保存本批报告和最新入口
    */
    void saveReport();

    /** 保存stdout/stderr而非丢弃异常现场
    */
    void drainOutput();

private:
    // 保留用户提供的UI资源
    Ui::LumaPlayerTestClass m_ui;
    // 媒体路径
    QString m_media;
    // CTaskThreadManager返回的管理ID，不是系统线程ID
    uint32_t m_commandThread;
    // 已提交命令，禁止重复叠加
    bool m_commandPending;
    // 规则素材路径
    QString m_fixture;
    // 本轮选择模式
    QString m_mode;
    // 选定且去重的用例
    std::vector<int32_t> m_selected;
    // 已删除而跳过的ID
    std::vector<int32_t> m_skipped;
    // 四个启动按钮，Qt父子管理
    std::vector<QPushButton*> m_buttons;
    // 真实视频目录控件，由Qt管理
    QLineEdit* m_videoPath;
    // Qt父对象拥有的视频目录选择按钮
    QPushButton* m_videoBrowse;
    // 准备阶段任务，用于协作取消
    std::shared_ptr<TestCommandTask> m_prepareTask;
    // Debug选择及只读路径控件，由Qt管理
    QCheckBox* m_debugCheck;
    // Qt父对象拥有的Debug产物路径输入框
    QLineEdit* m_debugPath;
    // Qt父对象拥有的Release产物路径输入框
    QLineEdit* m_releasePath;
    // Qt父对象拥有的Debug路径选择按钮
    QPushButton* m_debugBrowse;
    // Qt父对象拥有的Release路径选择按钮
    QPushButton* m_releaseBrowse;
    // 停止按钮
    QPushButton* m_stop;
    // 批次活动中
    bool m_active;
    // 用户要求停止
    bool m_cancel;
    // 命令行自动退出
    bool m_autoExit;
    // 子进程系统ID，退出后仍可关联日志
    int64_t m_childPid;
    // 默认文案和规模
    TestConfig m_config;
    // 根目录
    QString m_root;
    // 唯一批次目录
    QString m_batch;
    // 测试任务列表
    std::vector<TestJob> m_jobs;
    // 当前索引
    size_t m_index;
    // 是否已经结束
    bool m_done;
    // 本任务已收到终态，防止重复回调
    bool m_terminal;
    // 当前是否已请求正常关闭
    bool m_closeSent;
    // 超时失败标记
    bool m_timedOut;
    // 测试调度器自检模式
    bool m_selfCheck;
    // 首次取消或超时的时间，之后给予协作退出机会
    int64_t m_cancelAt;
    // 子进程管道
    QProcess m_process;
    // 看门狗
    QTimer m_timer;
    // 当前项耗时
    QElapsedTimer m_elapsed;
    // 整轮耗时
    QElapsedTimer m_total;
    // 完成项记录
    QJsonArray m_records;
    // 所有断言
    QJsonArray m_checks;
    // 进度文案，Qt管理
    QLabel* m_status;
    // 真实完成进度，Qt管理
    QProgressBar* m_progress;
    // 输出摘要，Qt管理
    QPlainTextEdit* m_output;
};

/* 【测试说明】
在 src/LumaPlayerTest 运行 version_release.sh，使用 VS2013 Release x64 编译播放器和测试程序。从 lib/LumaPlayerTest1.1.exe 运行用例，报告用 --output 指向本次测试目录。
用例、预期和实测在本头文件维护。带日期的发布位置、旧版本号和哈希仅用于识别对应历史批次。

流光播放器测试工程测试文档
2026-12-07 正式发布复验。Windows x64 两轮隔离登录/VIP 流程各完成 16 个阶段、15 次请求，确认解绑后重新登记。原生 Windows Qt 后端的用例 69 打开 4K H.264，两秒内实际送显 48 次颜色变化，最长送显间隔 77 毫秒。本机 Qt 5.5.1 的 offscreen 插件在模拟鼠标移入按钮、创建提示窗口时发生访问冲突（QToolTip::showText → QWindowPrivate::create），此离屏运行失败。Windows 发版验证使用原生 windows 后端。
当前验证（2026-12-06）：Windows x64 Release 1.1。下面的账户结果来自本机隔离的真实客户端网关、服务端网关、产品 101、AccountServer 与 MySQL 8.4.13（schema 6）。测试专用网络组件使用隔离身份。其他平台、正式网络、媒体全量回归和长时压力未在本批运行。
高分辨率播放回归（1.1，用例 68、69）：68 使用 2560×1440，69 使用 3840×2160。运行 LumaPlayerTest1.1.exe --mode case --case 69 --output <目录> 会生成带 PCM 的 MJPEG；追加 --hd-h264 会生成带 AAC 的 H.264 MP4。重复对比时可配合 --hd-h264 --fixture <此前同用例生成的MP4> 复用同一输入。分别观察连续两秒的实际送显图像、播放状态、音轨存在及刷新间隔。25 帧每秒的已知变化素材至少要有 20 次可见颜色变化，最长帧间隔须小于 350 毫秒；素材分辨率不符、停播或只有声音均不通过。此检查不测量物理扬声器输出，也不能覆盖任意码率和编码格式。
2026-12-07 Windows x64 Release 试运行。以同一份 H.264/AAC 素材对照，旧解码配置的 2160p 在两秒内显示 10 次颜色变化，最长已解码帧间隔 436 毫秒。通过标准 before 装入 SIMD 和多线程的 FFmpeg 后，1440p 显示 50 次；2160p 三轮分别为 50、45、39 次，实际送显最大间隔分别为 68、97、210 毫秒。MJPEG/PCM 的 1440p、2160p 分别为 49、48 次，实际送显最大间隔 72、64 毫秒。用例同时记录已解码帧变化和最终送显变化。
同批 Core 的用例 5、9、11、12、17、22、23、38、40、41、42、43 和账户状态检查通过，含 200 次线程停止与回收。隔离网关及 AccountServer 的账户界面走完 16 个阶段，产品服务恢复后可重新连接。3 个本机客户端在 3 秒内显式提交 279 次，连同 3 次初始查询均已结算，p95 为 15.950 毫秒、p99 为 15.957 毫秒。
账户测试使用 LumaPlayerTest1.1.exe，各模式用 --output 指定独占目录。联网测试使用隔离网关、AccountServer、LumaPlayerServer 和测试数据库。--mode account 和 --mode account-recovery 省略 --account-gateway-pid 时走正式的自动启动及登记入口。需要指定本批已运行的客户端网关时传 --account-gateway-pid <PID>；account-load 使用指定 PID。
--mode account-reopen --account-guard <隔离 Guard 路径> 在同一进程依次创建和销毁两个账户会话。将配套的 Guard 和 Manager 放在测试程序目录旁的 NetClientManager 目录，两个会话共用本批隔离环境。每轮都要通过登录和 VIP 界面流程，Guard 的 --ticket 在任务运行时应返回有效票据，在任务销毁后应查不到，第二轮应取得新票据。两份 GUI 报告分别写入输出目录的 1 和 2 子目录，程序退出码同时反映票据检查结果。
2026-12-07，Windows x64 Release 在禁止脱离的测试作业内通过 account-reopen。两个会话各走完 16 个阶段、结算 15 次请求，Guard 票据在每轮销毁后失效，重开取得新票据。播放器测试进程正常退出后，隔离 Guard 和 Manager 均仍在同一作业内运行。另一次冷启动中，产品服务离线后恢复，手动重连通过。指定 PID 的服务端账户路由 22/22、产品隔离及错误/取消 3/3 通过。
--mode account 在真实 Qt 登录与充值窗口走完注册、登录、错误答案、正确答题获得 180 秒 VIP、重复提交、刷新、重出题、取消订单和退出。15 次请求分别记录 operation、请求号、代次、传输终态、账户结果与端到端微秒数。
本轮按调用顺序的“操作号／毫秒”为 40016／5.98、40000／36.88、40003／11.96、40001／35.88、40005／11.96、40007／17.94、40007／17.94、40002／11.96、40007／11.96、40002／5.98、40004／18.88、40008／11.91、40005／17.94、40006／12.94、40010／12.96。15 次请求覆盖 11 种操作。传输均得到终态；答错按账户业务错误验证。
--mode account-recovery 在产品服务暂缺时启动，测试窗口报告离线后启动服务，并在输出目录写入 service.ready；预期手动重连后能完成同一账户流程。本轮通过。
--mode account-state 无需网关，检查旧响应不会续期、非法到期值、有效新凭证、时间上限及设备身份初始化失败退出连接等待，共 7 项通过。
--mode account-load --clients 3 --seconds 3 使用三个独立进程和设备身份查询渠道。本轮提交 286 次查询，加上 3 次初始查询，共收到 289 个成功终态。P95 16.00 毫秒，P99 16.04 毫秒，统计范围为任务接纳至终态。
证据清理（2026-10-26）：按用户“结束工作流”，删除整个“LumaPlayer新网关接入与整体回归”目录及登记的R1/R2/Audit独占临时根、两处Wasm桥测试目录和本轮生成的App/Test GeneratedFiles。包含最终/中间reports、日志、截图、自产素材、临时数据库、符号展开和备份；常规common/LumaPlayer/reports、common/LumaPlayerTest/reports及服务/Test reports均核对无残留。下文这些批次/JSON路径仅为历史身份，原始证据不可再读取；已有测试结论及未测限制仍保留，不冒充此次重测。正式测试源码、共用部署文件、三份产品文档及匹配符号保留，不新建common/LumaPlayerTest。
历史发布结论：2026-10-26按网关4.29重新构建五个目标并重打安装包，已发布common且发布后复验通过。本次为工作流外普通发布；验证及限制见第一节，实际身份见开发文档第十四节。更早缺陷/工作流批次不等于本次已重新执行，其清理说明不涉及本次GatewayRepublish-20261026证据。
证据清理（2026-10-23）：原“LumaPlayer登录与项目VIP充值”工作流已结束，原工作流目录及登记的LumaPlayerVip-20261016、LumaPlayerStandardBuild-20261019、LumaServerTestCleanup-20261019、CiniCMakeCleanup-20261019临时根已整体删除，含最终/中间报告和日志；common/LumaPlayer/reports核对不存在。以下这些路径仅为历史批次标识，不能作为仍可读取的测试或回退材料；本次不新增通过数，不把旧结果用于新网关验收。正式测试源码、程序、文档及匹配符号保留，其他会话的报告不清理。
2026-10-19网关SDK重发布（gateway-republish-20261019）：本目录按NetSender.dll真实依赖闭包更新14个Windows x64 Release网络DLL，变化模块的匹配符号位于symbols-LumaPlayer-20261019-network-sdk-refresh.tar.xz。现有App/Test/服务EXE及其他DLL沿用原字节；实际导入符号核对和隔离纯C接口探针通过，未重跑本产品GUI/账户/媒体全量测试，安装包二进制未重打。网络20组、原生76项和精确发布身份统一见common/NetWorkTest/测试文档.txt当前批次，不能用历史产品结果代表新组合的完整验收。

2026-10-19标准构建链验证（当前）：App/Test分别由原version准备依赖并使用原VS2013解决方案构建Release x64，不依赖已删除的播放器scripts、私有静态SDK或反查导入库。完整version内部日志无error/build failed；初期已检出并修复NetInterface解决方案漏登记依赖导致配置错配，以及DLL构建宏遗漏导致自链接。两个解决方案的依赖四组映射已同步，Debug只作配置核对，未执行Debug构建或运行；Test仍有既有FFmpegCpp C4251。
本轮独立预期：NetInterface消息接口实际由正式NetInterface.dll提供，账户仍初始非法；真实注册后VIP0、退出重登有效；错答不能获权益，正确答题仅产品101获得180秒VIP1，同订单重复不加时；缺服务达到原30秒预算后出现失败/重连入口，服务恢复后同一网络Task显式重连完成上述链路。改变构建链不能改变播放暂停、全屏、关于框及标题交互。动态导入必须在实际部署组合解析，变化模块PDB须与各自PE的GUID/Age匹配。
实际执行：正常账户run-030634-d3e789、缺服务恢复run-030719-aa7557及发布后common复验post-publish/run-031159-af40b3三批均stage11通过；每批六个自建进程正常退出0，真实SQL为产品101/VIP1、订单duration=180且fulfilled_until-confirmed_utc=180。五个指定瞬时ID21/22/30/32/43分别6/12/29/13/17条PASS，共77条、0 FAIL，均有GUI sequence complete并退出0；这是5个用例，不是77个用例。账号模式为既有--mode account/account-recovery的集成入口，不新增或重排稳定ID。
部署与限制：发布组合31个根目录DLL，其中19个原DLL未变，Account/NetSender/CSystem/Semaphore配套更新并增加8个必要网络DLL；App/Test及安装包已发布common，实际播放器窗口可见并正常退出0。14个变化模块匹配PDB以symbols-LumaPlayer-20261019-standard-build.7z极限压缩，完整性和解压原字节通过；精确SHA256见开发文档第十四节。证据根src/temp/LumaPlayerStandardBuild-20261019，结束工作流时删除，正式测试文档保留。未做全量、压力、Debug运行、K歌专项、其他平台实编译、安装执行、真人体验、180秒墙钟到期或远端正式部署验证；不将配置静态检查记为这些项目通过。

2026-10-17网关调用方同步（历史）：gateway-rebuild-20261017更新common的Account.dll和NetSender.dll及两者匹配7z符号；Qt应用EXE/Test/Core等沿用原文件。当时LumaPlayerTest配新双DLL运行真实Qt标题/账户窗口，注册→VIP0→退出/密码登录及伪造改密拒绝PASS，Account/Luma服务及网络均为同批新编译程序。GUI结果位于src/temp/gateway-rebuild-20261017/regression-final/luma-account/gui/account-gui.json，网络32组合和文件身份归common/NetWorkTest/测试文档.txt。
该2026-10-17批次未重打播放器安装包，后续2026-10-18独立账户/VIP发布已按当前DLL组合重打；不能把旧包当作当时新双DLL交付。该批未重测媒体、K歌或全部GUI用例。共享NetClientManager仍独立在同级common/NetClientManager，未复制到产品目录。

2026-10-16共享客户端网关后台常驻验证
使用本批新NetSender.dll、现有Account.dll和Qt播放器Test，实际账户注册→VIP0→退出→密码登录及伪造改密拒绝均PASS。客户端网关独立部署于同级NetClientManager目录，本目录移出私有EXE；LumaPlayer.iss不再将网关打入产品目录。后台/启动项/连续崩溃恢复/closed通知及路径专项均归common/NetWorkTest/测试文档.txt当前批次。媒体、K歌、手机及真实重启未重测。

2026-10-16网关超时回调修复验证
网关维护批次gateway-audit-20261016确认并修复NetSession超时回调提交新请求后误报时钟倒退。使用新NetSender.dll、现有Account.dll与播放器Test，在独占临时MySQL/双网关/独立业务服务中实际执行Qt标题→DialogManager→注册→VIP0→退出→密码登录，PASS；伪造改密凭据被拒绝。此次仅更新本目录NetSender.dll和NetClientManager1.1.exe，程序/账户/媒体文件保留；精确哈希及网络增量符号包见common/NetWorkTest/测试文档.txt第七、八节。未重跑全量播放、K歌、手机或持续压力。

2026-10-16账号/网关报告归档（不覆盖下文媒体与K歌历史批次）
本批网络33组全部通过；实际Luma Qt标题/DialogManager、产品101及独立AccountServer/隔离MySQL完成注册、退出和新TLS密码登录，普通VIP0真实可见，伪造改密验证被服务端拒绝。Account/NetSender桥接DLL及随包NetClientManager的发布身份已归入common/NetWorkTest/测试文档.txt第七节。
初始化非法身份的历史缺陷已在20261016-coverage的luma-fixed及fixed/luma-account复测通过；luma-after曾因隔离MySQL到期关闭超时，不算通过。后续singleton-account重新验证实际Qt；这些账号专项不是全量播放器、K歌、手机或公网性能回归。
原报告、截图和临时部署不再放common；用例说明与结果保存在本文和NetWorkTest测试文档。runtime缓存nodes.cache可自动再生，不随安装包必带；音视频/K歌模型、依赖、许可证及匹配符号属于运行/调试资源继续保留。本次仅归档清理，无业务重测。

2026-10-16工作流结束说明：用户要求结束全部工作流。网络初版与网关集群两条流程的成果已归位到正式源码、发布程序和需求/开发/测试文档；原始报告、日志、截图、临时工具链、隔离测试数据、构建中间文件及旧版本过程备份按规则清理。下文历史批次名和报告文件名仅标识当时验证范围，不再作为可访问文件；最后发布身份及验证摘要以common/NetWorkTest/测试文档.txt第一、六、七节为准。正式源码、可复用测试、当前程序及匹配符号、配置和语音资源保留。迁移备份曾在结束时保留；CookServer中的旧迁移源、备份及工具已按用户后续指令移除，真实数据库未删除。本次结束不新增功能或目标系统验收。
更新日期：2026-10-26（网关4.29整套重发与定向验证；本次事实见第一节）
2026-10-26 历史部署：common/LumaPlayer/LumaPlayerTest1.0.exe与同目录播放器共用当前配套运行库、res及karaoke资源，实际闭包和当前身份见第一节及开发文档第十四节；不另建common/LumaPlayerTest。以下36项/481条、3项/37条、合并部署四项/44条均为此前历史结果，不与本轮完整67项或其他独立批次相加。
最近完整回归（2026-10-09历史）：Windows x64 Release批次20261009-180941-051，66项全部通过（56瞬时、10有界压力），125次进程作业，报告汇总995条PASS、0FAIL/取消/未执行，总耗时563.9秒。19/20按默认各120秒，34按默认60次，60生成50分钟PCM作磁盘/覆盖/快照测试，未缩短默认强度。真实素材目录为用户桌面，只读选择；fixture由测试程序生成。该批测试EXE为release-stage/LumaPlayerTest1.0.exe，SHA-256为F5C4D23DF0F5ADB12878916B72487337A70E7CFFEECB7CE2E2D08D267A41E8DC；同一EXE/PDB已同步lib，common测试EXE仍不更新。正式产品15个变化模块已从已测暂存组合增量发布；20个DLL及EXE实际路径/哈希、画面/音频初始化和退出0另核对，身份见产品开发文档。本轮2026-10-10是指定回归，不把上述历史全量算作当前源码全量通过。
基础库独立回归：机械提取各库现有同文件注释main，仅在本轮临时目录生成调用实际新DLL的测试程序，不改正式测试源码布局。Semaphore13项PASS、0FAIL、11项平台/环境SKIP、47条检查；CStringManager46、CSystem27、IntDateTime17、ReadWriteMutex11，共148条通过。含有界多线程、Windows跨进程信号量和读写锁；SKIP及非Windows分支不算通过，148条不冒充148个LumaPlayer稳定ID。
原生输入与失败记录：首批误将ORT设置为目录，56/58未到真实推理；隐藏启动下53/65/66鼠标目标失败，正常取消该批次，不能计完整通过。参数修正后五项独立通过。第二批完整执行66项时65的第二次MP4选择偶发失败，之后因测试未关闭保存框而触发看门狗；原始失败保留，不写成程序自发崩溃或已证实根因。测试增强原生点击的命中/前台PID/按键状态、500ms选中状态及仅保存框区域截图，保持真实SendInput和原断言，不以setChecked或模拟Qt点击替代；失败收尾在测试自身丢弃零增益合成录音、关闭模态框，再正常回收播放器，避免等到看门狗。诊断与启动压力并行曾实际记录前台被另一个自建进程占用，该次诊断无效；不以此断定所有旧失败原因。随后65顺序三次完整通过（各58条），最终固定产物、无并行GUI探针的全量批次66/66通过。默认资源58另17条PASS，取消ORT/模型环境覆盖后验证伴奏生成、切换、保存与取消；不与全量995条混算。
本轮边界：没有Debug、其他四端SDK/实机、物理插拔、真人听感或声学往返延迟测量；50分钟合成数据不是50分钟硬件耐久。测试通过不等于开源库无bug、全部竞态已排除或商业许可审核完成。本轮工作流报告/素材/诊断/展开符号/备份曾位于src/temp/LumaPlayerDependencyCleanup，已按用户结束指令整体删除，结论保留本文；不清理shared include/lib或其他会话产物。
收尾状态：2026-10-10已按用户指令结束“LumaPlayer代码规范整改”；整个工作流目录、CodeStandards-20261010和前序相关ErrorPolicy-20261010临时目录，以及本轮确认生成的App/Test GeneratedFiles、自建发布检查进程日志均已删除，包含原始报告、自产素材、试运行、隔离构建、备份和展开符号。common/LumaPlayerTest/reports确认不存在；305份正式源码、产品/测试部署文件及符号哈希与清理前一致，正式文档和include/lib保留，tools永久材料、用户日志及其他会话未清理。较早的src/temp/LumaPlayer和src/temp/LumaPlayerCore缓存因本轮归属未确认而保留，边界见产品开发文档。前序“LumaPlayer K歌依赖清理”和“LumaPlayer K歌功能”已结束。本文保留稳定ID、独立预期、历史结果和未测限制；已清理目录中的trial、reports、日志和备份路径仅作历史身份，不再是可读取证据或可执行入口。旧批次的等待/未发布状态不代表当前正式产品状态，本次收尾未重跑测试或发布测试EXE。
最终LGPL依赖验证：dynamic-stage采用新App/FFmpegCpp、common原Core及12个旧DLL，加SoundTouch和五个FFmpeg共享DLL。Windows x64 Release相关瞬时ID22/32/39/41/49/57/58/61/64/65共10项，checks.json共195条PASS、0条FAIL，全部退出0且有最终result=0。测试EXE SHA-256为C76E534464811FF355E411236E11EC0B83DB7A8BC24D74DE41C253BE83ECE653；本轮未更新common/LumaPlayerTest二进制，结束时删除该临时测试EXE。dynamic-final-<ID>只作批次标识，临时run-tests.ps1不再作为后续入口；旧正式测试EXE不代表当前源码覆盖，需按第一节重建再执行。
可替换性：保持App/Core/FFmpegCpp/Test不变，在dynamic-replacement中只将SoundTouch MT运行DLL替换为兼容MD运行DLL，再执行39/49，两次、29条PASS、0条FAIL且完整收尾。新增49在旧静态FFmpegCpp基线dynamic-static-baseline-media-49中实际检出6个共享模块内部断言FAIL，karaoke-pitch-shift.txt逐项记录，checks.json汇总为1条FAIL；其他移调断言通过，证明新增断言可检出旧集成方式。最初dynamic-static-baseline-49未传Fixture，未到内部断言，是无效基线证据。检查条目和legacy内部断言不混为用例数，结束后只保留本文结论，不保留原报告。
边界：SoundTouch8组Windows库编译通过不是8组产品测试；本批没有Debug、压力、全量、其他四端SDK或真人听感验证。FFmpeg旧DLL的源码完全对应关系未核实，测试通过不是商业许可审核。正式部署身份、符号及未决项见产品开发文档第十节；本轮报告和基线均登记于CorePortable临时目录，结束工作流时整体删除。
正式部署核验：20个本地DLL及EXE均与已测组合哈希相同，Core及12个基础DLL保持原值。正常桌面权限两次直接启动common产品，实际模块路径、推理资源、系统CRT及正常退出0通过，日志dynamic-release-desktop-smoke.log、dynamic-release-desktop-repeat.log。第二次沙箱探针音频前置报不支持PCM后关闭超时且未出现Shutdown begin，不混进通过数；桌面未复现，根因未证实，未因此更改产品。归档的16份PDB全部匹配，5个FFmpeg vendor PDB历史缺失，不能宣称21个模块均有完整源级符号。
此前K歌发布验证：2026-10-08新播放器已发布common/LumaPlayer。17项相关Release瞬时用例、350条PASS、0条FAIL，验证组合为新EXE/Core/FFmpegCpp加正式目录保留的12个旧DLL。测试程序实际路径src/temp/LumaPlayerCorePortable/release-stage/LumaPlayerTest1.0.exe，SHA-256为84B64A6F11CB4E5DABD0FB16F6972C1EC999EF4BFB169A1027EBC8A1586B6A83；本轮不更新common/LumaPlayerTest二进制，新用例以src/LumaPlayerTest源码及本次程序为准，不把旧正式测试EXE视为已经具备66项覆盖。
历史K歌发布批次：22/39/49/50/53/54/55/56/57/58/59/61/62/63/64/65/66；非GUI用例显式传入测试程序自产8秒Fixture及匹配Runtime/Model。报告22为release-compatible-22，其他为release-compatible-media-<ID>，均有退出0、最终result=0和完整checks.json，17项共350条PASS；检查时间区间合计62秒，不含启动/准备。无全量、压力、Debug或其他端验证。最初39漏Fixture失败，补齐输入后通过，失败不计入通过数。临时包装脚本、报告及程序结束时删除；今后按第一、四节的正式构建/CLI入口运行，不复用该临时Package路径。
发布后核验：直接启动common的产品EXE，确认14个仓库DLL加载自正式目录、推理文件哈希及系统CRT路径正确，正常退出0；release-smoke.log保存结果。产物和PDB身份见LumaPlayer开发文档第十节。以上临时程序、报告、素材、展开符号及脚本均在已登记CorePortable目录，结束工作流时删除，本文及正式产品保留。
文档职责：说明测试工程如何构建、生成素材、选择用例、判定结果及维护测试登记。测试工程源码、测试程序和测试文档必须保持同一版本；工作流运行期间产生的reports目录属于临时证据，结束工作流时整体删除，结论需先整理到本文或产品开发文档。
2026-09-29工作流定向验证：Release x64 ID32执行12项检查，12 PASS/0 FAIL；覆盖标题顶边与全宽、外缘无描边、扩散级别2阴影层实际显示、标题/正文几何、拖动和两种关闭。最终报告与截图在本轮工作流目录历史批次LumaPlayerTest-ID32-border-shadow-final（原始报告已清理）；仅定向检查，不是全量或压力测试，结束工作流时清理。

一、工程入口
网关4.29整套重发验证（2026-10-26，当前）：没有业务源码修改；原App/Core/Test/Server/ServerTest工程全部Release x64重编成功，复用当前配套动态SDK及冻结的公开静态SDK。2247项输入哈希构建前后保持；37模块、5769个非系统具名导入核对通过。独立预期为账号状态时钟不因缓存响应续期，既有定位/调速/播放/全屏/帮助/移调行为不变，客户端与最新服务通过真实网关得到正确失败/取消终态。
实际执行：候选account-state六项全true、pass=true、退出0；media选择5/22/30/32/40/41/49七个瞬时用例，94条检查全部通过，作业合计14.453秒。server-rpc复用正式run_luma_server入口，选择边界9/9、两个未知请求FAILED和一个取消CANCELLED、有序停止全部通过，0.788秒、五个自建进程退出0且cleanupErrors=[]。
发布后：common实际Test/Core及保留依赖再执行5/22/32/49四项，27条检查通过，5.652秒，不与候选相加为11个唯一用例；common实际服务/Test再次完成同一真实RPC与9项边界，0.746秒、五个自建进程退出0、cleanupErrors=[]。正式播放器EXE实际窗口出现、正常退出0，player-smoke.json记录；只将该自建进程日志移入临时根，不移动用户其他日志。common正式符号读回与当前模块匹配；安装包成功重打并包含最新网络库及外部SDK的Qt/CRT，不包含Test或符号。
证据和限制：src/temp/LumaPlayer/GatewayRepublish-20261026保存上述报告、输入/导入/发布身份及备份，另有Core/Test/ServerTest同名独占构建根，属于此次普通发布。只做指定瞬时和有界RPC验证，没有重跑67项全量、压力、真实账户数据库/注册充值闭环、其他OS或安装/卸载；不拿上游网络107项或此前账户stage16算本次产品已测。本节以下同日缺陷复核为先前批次，其产物SHA已被本次替换。

缺陷复核验证（2026-10-26）：Windows x64 Release，App/Core/Test重新构建成功，沿用现有工具链/动态依赖；仍有FFmpegCpp既有C4251警告，不称零警告。原服务端源码及产物未变，复用原正式测试入口验证。证据根为src/temp/LumaPlayer/Audit-20261026，随本工作流结束清理；本轮未结束。
独立预期：普通订单/渠道响应和错误答题不能为旧身份或VIP重新开始计时；过期会话不得恢复合法身份，真实新服务器时间可以更新身份。定位后再调速，两项已接纳操作必须按顺序生效并输出目标视频帧；测试超时的借用回调状态必须存活到Core收敛。权限/操作预期来自已有契约，不从当前错误实现反推。
2026 年 10 月验证记录。账号时钟入口：LumaPlayerTest1.0.exe --mode account-state --output <独占目录>。account-state.json的六个边界字段及pass必须全为true，进程退出0；覆盖缓存响应/错答不续时、过期会话不复活、负VIP到期时间拒绝、新证明生效和估算溢出饱和。负时间由正式Account SDK原有校验拒绝；本入口不需要网关，也不替代真实联调。测试私有时钟控制只改变测试对象的单调经过时间。临时恢复旧校时行为后回归退出1；恢复修复后account-state-fixed/final均退出0，六项通过。无效初轮测试消息缺字段曾失败，仅作为夹具修正记录，不算产品通过。
定位排序入口：稳定ID5中的有界视频回调门闩先让真实工作线程进入回调，再入队seekToAsync和setPlaybackRatePermilleAsync，放行后检查Playing、2倍速和实际目标帧。seek-rate-old在旧Core上前置检查通过而排序断言失败；修复后通过，不以随机重复未崩溃替代检错能力。ID49正常升降调与越界回执回归通过；回调超时分支的寿命修复已按uninit收敛契约核对，未宣称动态复现该超时分支。
实际回归：media-fixed执行5/9/12/17/18/22/30/32/39/40/41/42/49/50/51/57/59/62/65/66/67共21个唯一用例（19瞬时、2有界压力），340条检查、0失败，作业耗时合计78.214秒。编码/换行及登记文字收尾后，最终字节另执行5/22/30/32/40/41/49七项，94条检查、0失败，14.943秒；两批不相加为28个唯一用例。media-directed为修复Core前的较早21项，只保留历史，不为新Core背书。
真实账号与服务：account-integration/account-recovery均到stage16、独立SQL符合产品101/180秒及履约/取消预期，两批各六个自建进程退出0、cleanupErrors=[]。正常批次11种请求共15条计时样本，151.753至663.943ms；样本很少，不计算性能分位数或声称改善延迟。service-directed的既有9项选择边界、真实网关未知请求FAILED两次/取消CANCELLED一次、有序关闭通过，五个自建进程退出0。未替换或终止正式网关，不向公网账户库写入。
交付限制：只增量发布App/Core/Test与安装包，完整符号仍含29份当前自有模块PDB并核对GUID/Age和归档读回；未变模块沿用匹配原PDB。安装包构建成功但未执行安装/卸载。本轮没有全量67项、长时压力、Debug运行、其他四端实编译或真人听感验证，不以逐行检查/短测宣称绝对无bug或无泄漏。
发布后复验：common-account使用实际common Test/Core与保留依赖，真实账户闭环stage16、独立SQL通过，六个自建进程退出0；common-media的5/22/32/49四项全部通过。common-identity.json从正式符号包读回29份PDB，逐一匹配实际部署35个产品EXE/DLL中的自有模块；六份第三方媒体DLL无PDB按既有策略保留限制。common无Qt官方DLL，也未重建私有gateway目录。

发布留存核验（2026-10-26）：按用户新规则，每产品仅保留一份最新完整符号包；LumaPlayer含29份当前自有模块PDB，Server含2份，全部从正式包读回后与当前PE GUID/Age匹配；已有未变模块PDB合并入新包，34个旧包已删除。六份第三方媒体DLL按既有策略未包含PDB，不声称第三方符号齐全。移除common/LumaPlayer五个官方Qt DLL，保留QtControls/DialogManager及全部模型、资源、许可；其他运行二进制和安装包哈希不变。当前包名/大小/SHA256见开发文档第十四节，10月24日符号包身份变为历史，不再关联已删除旧包。
轻量执行：在本次进程环境优先x64 Qt SDK，不修改系统PATH；common实际App可见窗口/正常退出0，实际加载Qt路径均为SDK。沿原--run specified --ids 21,32入口，两个瞬时用例/两次作业全部通过，2.2秒；仅验证窗口和移除本地Qt后的基本运行，不称全量或媒体/账号重新通过。源码和安装脚本未改，安装包仍由.iss从SDK纳入官方Qt，未重新编译/打包/安装。报告及符号整理计划在src/temp/LumaPlayer/GatewayAccount-20261024/release-policy-20261026，结束本流程时删除。
前次回归（2026-10-24，R2已确认）：Windows x64 Release，原App/Test/Server/ServerTest工程、当时动态SDK及StandaloneNetwork静态SDK；复用已准备依赖，不声称完整重跑version或Debug。AccountTask使用实际src/NetSender C句柄与accountClientRequest；账户测试仍在LumaAccountGuiProbe及既有main入口，不另造测试工程或稳定ID。真实Qt标题/DialogManager、AccountServer、Luma服务及回环诊断双网关均参与，不以SDK存在或进程就绪代替业务成功。
独立预期：初始非法；注册及登录后普通VIP0；错答拒绝且无权益，正确答题只为产品101增加180秒VIP1，同一成功订单再次答复不延长；刷新/查单/新题/取消不得丢认证或改变已有VIP。独立SQL要求两张订单均product=101/duration=180、一张fulfilled一张cancelled，唯一VIP行product=101/level=1/until等于履约值、唯一测试用户。缺Luma服务必须在原30秒预算后明确失败、仍无身份，原任务显式重连后恢复完整链路。服务未知请求明确失败、取消恰有一个终态，其他请求不被连带取消。
媒体结果：media-release-final完整67/67通过（57瞬时、10有界压力），126次作业、1022条检查、0失败/取消/未执行，555.7秒；保留19/20默认各120秒、34默认60次启动退出及其余默认强度。此前media-final同样67/67通过，不相加为134个用例。最后仅将通知结构移出类作用域并整理注释/换行，再重编四程序；未改媒体算法/逻辑，最终字节另跑21/22/30/32/33/34/37/43/53/63/65/66十二项、真实账户/恢复及8客户端负载，不冒称格式收尾后再次完整跑67项。
账户结果：account-format-final与recovery-format-final均stage16通过，每批六个自建进程正常退出0、cleanupErrors为空，独立SQL符合上述预期。覆盖40000注册、40001密码登录、40002查询状态、40003退出、40004刷新会话、40005出题、40006查单、40007答题、40008取消、40010换题、40016渠道查询，共11种实际使用操作。错误答复为ACCOUNT_WRONG_ANSWER(7)，其传输成功不计业务成功。错误/正确、重复订单、会话刷新等新增断言在正式Probe中，延迟样本附于account-gui.json；原号和代次用十进制字符串避免64位精度丢失。
逐接口延迟（上述两批，小样本，单位ms）：40000成功n=2，599.042至604.241；40001成功n=2，619.460至631.549；40002成功n=4，153.460至172.096；40003成功n=2，150.224至161.268；40004成功n=2，167.732至183.349；40005成功n=4，146.868至169.295；40006成功n=2，151.692至152.703；40007成功n=4，147.223至172.809、错答n=2，156.941至165.500；40008成功n=2，161.828至169.327；40010成功n=2，169.419至171.595；40016成功n=2，154.329至156.670。原始值、发起至匹配终态的steady_clock微秒、操作/结果/代次/原号保存在报告；不以n=2的范围推断稳定p95/p99，不为凑写入样本放宽认证限额或重放请求。
查询负载：新增正式--mode account-load --account-gateway-pid <本轮PID> --clients <1至8> --seconds <1至30> --output <独占绝对目录>；每个客户端是实际LumaAccountSession，每20ms最多按空闲状态提交一次QUERY_CHANNELS，暖机后计时，单请求原期限10秒，总看门狗有限。要求全部真实成功、结算数=显式提交数+各客户端初始查询数，至少每客户端每秒1次，p95<=500ms/p99<=1000ms，最后停止并加入所有任务。1客户端30秒179次显式/180次结算，p95=171.703/p99=185.005ms；4客户端30秒780/784次，169.553/183.440ms；结构整理后最终8客户端30秒1581/1589次，169.021/184.469ms，全部PASS。只读查询吞吐不代表认证写入、远端网延迟或无限并发能力。
资源与边界：每秒采样本批各进程CPU累计、私有内存、工作集及句柄，保存resources.json。8客户端原通过批次暖机10秒至结束，客户端私有内存27.72至28.22MiB、句柄1013至1014；客户端网关5.12至5.04MiB/789至789，服务3.24至3.17MiB/267至267。报告缓存本身占内存，短窗口不能证明无泄漏；所有本批进程退出0，不遗留后台夹具。复用AccountServerTest现有16/17/26/102/104/105/109/111/112/119共10/10，含产品/等级隔离、负向输入、取消/同步异步保序、16个在途加8个明确拒绝、返还容量、12次客户端生命周期、服务重启恢复及迟到旧响应；保留其development档，不冒称正式长期压力或所有UI入口都已触发这些负例。
服务与Wasm：最终service-release-final四组PASS（选择9/9、未知请求FAILED两次及预留CANCELLED一次、服务和诊断宿主正常停止），0.656秒，5个进程退出0。Wasm32与Memory64分别以当前生成NetPeer/Account执行公开绑定28条、Account桥57条，四份报告PASS；只证明Node绑定/ABI/资源释放和同运行时桥接契约，不代表真实Wasm联网、微信/手机实机或五端编译通过。
环境与失败记录：输出根src/temp/LumaPlayer/GatewayAccount-20261024；服务构建根src/temp/LumaPlayerServerTest/GatewayAccount-20261024。只读D:/Backup/Downloads真实素材及Test自产AVI/WAV，模型/ORT通过指向候选实际文件的环境变量指定。正式NCM PID21968未停止/替换，不向公网或正式库写入。初批旧默认Release路径使执行前失败；沙箱不能完成桌面输入且ORT变量缺失；旧common GUI库与当前SDK不匹配、原生点击命中其他进程窗口，均保留失败，不计通过。Test改同目录默认路径、自动失败非模态退出、激活自身窗口再真实SendInput；第37项松开会定位换帧，旧截图逐RGB比较不成立，改按正常颜色alpha的source-over上下界且检查按下/拖动状态均已复原，保留其他视觉断言，不放宽为任意颜色。
修复反例：load-formal-8因排队任务初始化时connecting为false而过早判失败；产品改为排队即连接中并处理线程获取失败，后续8客户端批次通过，新增冷启动状态断言。account-final曾在标题展开前点充值停于stage7；Probe等待实际展开动画后触发，不改生产动画，后续正常/恢复均通过。media-format-delta首轮误传--run为编号列表，退出2且未进入用例；改为正式--run specified --ids后重跑，不算通过或产品崩溃。
交付边界：本轮无账户能力缺口，不建空需求申请；Account/AccountServer和网关源码未改。Installer构建、正式common精确身份及发布后复验结果见开发文档第十四节的本轮交付段。未验证其他OS编译/实机、远端生产部署、安装/卸载执行、真实支付、180秒墙钟到期、硬件插拔耐久或真人听感，不把自动媒体检查写成这些项目通过。所有报告/夹具/备份均属本工作流临时项，用户仅免口令和授权发布，尚未授权结束清理。
前轮实际基线（2026-10-23，非R2验收）：从lib/StandaloneNetwork/x64/Release隔离复制1441项（约220.5MiB），复制前后原输入及副本SHA256逐项一致；原SDK不回写。MSBuild12按原Server/ServerTest.vcxproj，用既有StandaloneBuildRoot及独占OutDir/IntDir成功重建Release x64，均退出0。执行现有run_detailed_tests.py的run_luma_server入口，经本轮复制的NetWorkTestNode/Client诊断宿主建立回环IPC/TCP/TLS链，网关选择9/9、两个未知请求各收到FAILED、预留请求收到CANCELLED，服务及诊断宿主有序停止。result.json为pass=true、cleanupErrors=[]，5个自建进程均退出0，运行0.703秒；未启动Account/数据库，不证明真实账户业务已好。
证据及无效尝试：src/temp/LumaPlayerServerTest/GatewayMigration-20261023-baseline内保存sdk-inputs.json、build-service.log、build-server-test.log、selection-baseline.log及rpc-baseline/result.json/各进程日志。首次CLI准备因PATH无node停止、随后一次Python命令引号错误未进入测试；改用Python3.13直接调用既有有界函数完成上述有效批次，未新增测试脚本或把无效尝试算通过。Wasm仅确认当前32/64生成绑定和模块存在，尚未执行；无Account联调、GUI、67项全量或发布。该临时根须在本工作流结束时清理。
本轮最终交付复验：格式/类型组织收尾后的十二项定向用例全部通过，11瞬时/1压力、71次作业、298条检查、223.1秒；与完整67项不累加为79个唯一用例。common实际账号及服务闭环post-publish-account至stage16、独立SQL通过，六个进程退出0。common实际App的34号默认60次启动退出全部通过、168.5秒；common实际8客户端30秒1604次显式/1612次结算，p95=167.544/p99=182.039ms，通过且cleanupErrors为空。
发布后资源补证：post-publish-load-8同时记录真实线程数；暖机10秒时客户端23、客户端网关12、服务11、Account服务18线程，末期释放阶段分别收敛，所有本批进程正常退出0。CPU/私有内存/工作集/句柄/线程曲线均留resources.json，不以单次进程结束声称长期无泄漏。发布核验26个文件及32个保留资源身份，34模块与候选相同；两份正式tar.xz读回14份PDB全部匹配实际common PE，5份vendor FFmpeg无PDB如实记录。安装包构建成功但未执行安装/卸载，其他未测限制不变。
源码目录为src/LumaPlayerTest，解决方案为src/LumaPlayerTest/LumaPlayerTest.sln，不因部署合并而删除或改名。Windows当前目标为VS2013、Qt5.5.1、C++11、x64；Release程序为LumaPlayerTest1.0.exe，Debug程序为LumaPlayerTestd.exe。正式Release部署在common/LumaPlayer，包含67项稳定用例及独立账户模式，当前SHA-256为fb01cfcea72537b8644b1a9156c624ba20e088f1c35d534e0c9009b1a5d46eab；登记数量不等于本次已执行数量。用例56增加完整本地CRT组路径校验，无本地组时保留系统回退校验，不增加ID。Test把GUI用例编入实际LumaPlayer源码，Core用例不依赖Qt，CApiSmoke.c检查纯C入口；正式播放器EXE的直接启动核验另行记录。
可复用构建入口：按src/LumaPlayerTest/version_release.sh准备依赖，再打开原VS2013解决方案构建Release x64，或用MSBuild12对src/LumaPlayerTest/LumaPlayerTest.sln传/p:Configuration=Release和/p:Platform=x64。程序输出lib/LumaPlayerTest1.0.exe；Qt运行库/插件、Core、KissFFTCpp、FFmpegCpp及六个LGPL动态库须与配置匹配。2026-10-19构建整改将Account、NetSender及传递动态依赖纳入标准version/before链，Test与App共用这些正式库，NetInterface消息接口不再依赖Account私有桥接导出；Debug由各API选择带d的库，不能同时硬编码Release Account.lib。KissFFTCpp通过其before/after准备公开头及选定配置DLL/LIB，Core before准备lib/karaoke，不从已删除的旧sources/license目录或tools中的C/C++源码取构建输入。先检查version内部日志、实际产物及依赖闭包，不能仅凭已有同名EXE判断构建成功；正式构建不依赖播放器scripts、私有静态SDK、临时props、common旧DLL或stage。该构建整改复用现有账户/VIP和窗口用例，不新增媒体稳定ID；实际验证结果另按批次记录，不将构建入口说明视为已经测试通过。
纯C完整链接入口：2026-10-10已将原portable/CoreLinkCheck.c的main合入现有CApiSmoke.c，删除portable目录。正常Test仍按C编译RunPureCApiSmoke；src/LumaPlayerCore/scripts/CMakeLists.txt的目标SDK分支创建LumaPlayerCoreLinkCheck，以LUMAPLAYER_CORE_LINK_CHECK启用同文件main，直接加入全部Core对象，不以静态归档成功冒充最终链接成功。2026-10-12已将SDK配置合入原CMake入口，构建参数、目标及测试源码不变，没有因此重跑功能用例。Windows此前实际编译并运行C smoke；Linux/macOS/Android/iOS目标SDK完整链接未在本机执行。

二、测试类型和稳定ID
TestCaseRegistry.h/.cpp是唯一登记入口，ID、名称、类型、引擎和超时必须与本文同步。瞬时用例用于一次操作和短链路回归，压力用例用于重复、长时间或停止竞争；压力用例不因未执行而计为通过。
1 C++生命周期边界（瞬时，legacy）
2 反复初始化释放（压力，legacy）
3 C接口生命周期（瞬时，legacy）
4 C接口媒体操作（瞬时，legacy）
5 媒体控制、预览和短AB（瞬时，legacy）
6 配置与错误描述（瞬时，legacy）
7 完整缓存循环（压力，legacy）
8 前缀缓存循环（压力，legacy）
9 最新预览与安全退出（瞬时，legacy）
10 AB移动与取消（瞬时，legacy）
11 帧边界、PCM倍速及倍率边界（瞬时，legacy）
12 回调重入和关闭（瞬时，legacy）
13 AVI/MP4切换和像素（瞬时，core）
14 AB帧边界（瞬时，core）
15 播放中AB（瞬时，core）
16 AB重入（瞬时，core）
17 退出竞争（压力，core）
18 多Core隔离（瞬时，core）
19 长时播放（压力，stress）
20 长时循环（压力，stress）
21 空窗口（瞬时，gui）
22 单击判定后切换播放，完整双击序列不改变播放状态（瞬时，gui）
23 进度条拖动跟手（瞬时，gui）
24 左右键跳转（瞬时，gui）
25 小数跳转步长（瞬时，gui）
26 播放中AB菜单（瞬时，gui）
27 暂停右键定位（瞬时，gui）
28 AB逐帧编辑（瞬时，gui）
29 重置（瞬时，gui）
30 全屏、最大化、Esc（瞬时，gui）
31 图钉和Esc（瞬时，gui）
32 帮助模态框：标题铺满内容宽度、偶数尺寸和正文位置（瞬时，gui）
33 关闭竞争（瞬时，gui）
34 启动退出重复（压力，player）
35 日志落盘、诊断字段、关闭与采样（瞬时，core）
36 选择规则（瞬时，core）
37 按钮和进度圆点视觉（瞬时，gui）
38 线程停止竞争（压力，core）
39 流式音频分块一致性、音调/时长/连续性及实际播放供给（瞬时，legacy入口，由CoreTestTask执行增强断言）
40 1/2/5倍速下进度单击定位并持续输出后续真实帧（瞬时，gui）
41 播放2倍及暂停5倍AB实际完成及时，清除淘汰在途解析（瞬时，gui）
42 AB与连续调速后24次前后跳转并持续解码（压力，gui）
43 超大视频初始尺寸不超半屏，等比例居中且保留窗口状态（瞬时，gui）
44 输入取消与换视频隔离（瞬时，gui）
45 测试素材与报告失败边界（瞬时，core）
46 K歌录音时间轴覆盖、静音空白与变速映射（瞬时，legacy入口，由CoreTestTask执行）
47 K歌PCM区段、跳过静音、覆盖保留、输出映射与容量边界（瞬时，legacy入口，由CoreTestTask执行）
48 K歌PCM时间线C ABI初始化、写入、静音读取及清理（瞬时，legacy入口，由CoreTestTask执行）
49 K歌-7至+7半音频率、时长、越界拒绝及Windows LGPL动态库（瞬时，legacy入口，由CoreTestTask执行）
50 麦克风增益/静音/监听隔离与饱和混音（瞬时，legacy入口，由CoreTestTask执行）
51 麦克风块播放录入、暂停监听不录、静音间隔、变速映射及覆盖（瞬时，legacy入口，由CoreTestTask执行）
52 麦克风监听采样率/声道转换和分块累计帧数（瞬时，legacy入口，由CoreTestTask执行）
53 真实麦克风默认关闭、设备切换、暂停监听、静音恢复和录制门控（瞬时，gui，需实际音频设备）
54 Core原生麦克风生命周期和参数边界（瞬时，core）
55 FFT封装边界、MDX-HQ5频谱平面排列、独立幅相及直接频谱重建（瞬时，core）
56 MDX-HQ5完整模型链、采样帧数、进度/取消及Windows预期CRT目录选择（瞬时，core，需本地小模型；完整私有组时检查四份，无私有组时检查系统回退）
57 麦克风/混音MP3/MP4真实解码及时间线（瞬时，core，Windows系统编码）
58 分离进度、保存选择、原子写入和取消保护（瞬时，gui，需本地模型）
59 录制时禁止AB/片尾循环，结束后恢复（瞬时，core）
60 长录音磁盘分块、覆盖与快照（压力，core，有界50分钟合成PCM）
61 奇数尺寸视频导出（瞬时，core）
62 录音定位变更标识（瞬时，core）
63 最小窗口完整麦克风工具窗、增益映射和麦克风移除（瞬时，gui）
64 通用编码器边界与能力检测（瞬时，core；Windows无FFmpeg编码器时验证同接口原生后端）
65 录制停止与浮窗寿命、取消重开、原生保存及整曲MP4（瞬时，gui，需实际音频设备及模型）
66 播放中保存框内单选、无额外弹窗、保持存活及取消（瞬时，gui，无需麦克风及模型；保留原ID）
67 K歌常规错误返回、存储边界和失败后恢复（瞬时，core，无需麦克风及模型）
当前源码登记为67项：57项瞬时、10项压力；历史66项批次只代表当时覆盖，不算新增67已测。新增用例只能追加稳定ID，禁止复用已删除ID。
用例67：创建临时存储，按独立给定PCM检查追加偏移、完整长度和逐样本读回；非法偏移、跨EOF及非零长度空指针读写必须返回false并保留已提交内容，64位不可表示的追加须在IO前返回UINT64_MAX，不尝试写超大文件。零长度EOF读写/追加允许空指针；失败后可继续正常追加静音并写入读回。公开C接口对非法分离选项、空源/运行库/模型、非法导出参数返回诊断；容量1的诊断缓冲必须终止且不破坏两侧哨兵。导出在初始进度取消时返回Canceled，不能打开输入或创建输出。使用测试自身目录，不故意崩溃、不抛异常模拟业务失败；预算30秒。不覆盖真实磁盘满、硬件故障或内存耗尽，模型/成品仍由56/57验证。
2026-10-08框内单选修正验证：CorePortable/历史批次inline-final-66（原始报告已清理）、65、58共3项、97条PASS、0条FAIL，退出0且全部完成；含真实单选、取消重开、原生路径保存整曲MP4并解码首尾画面。未跑全量/压力/Debug，不保证其他弹窗不被外部软件拦截。首次inline-save-66选择状态等待超时，未证实原因；增加原生点击提交和选中状态日志后diagnostic/final均通过，失败记录保留且不混入通过数。
用例65：自产8秒视频，实际模型生成伴奏，真实麦克风增益0（只写零采样，不保存用户声音）。系统鼠标从独立浮窗开始并停止录制，歌曲保持播放；真实点击框内音轨/格式单选项，核对鼠标目标确属对应控件，选中MP4后保持至少1.2秒仍存活且播放，不以setChecked代替实际交互，不创建额外Popup。取消原生路径框、取消保存选项均须保留录音并可重新进入。另用同步鼠标分发验证事件必须先返回、模态操作随后执行，防止发送者在自己的事件栈上被销毁。最后经原生路径框写出临时MP4，检查音视频流、完整源时长及首尾画面可解码，不仅检查文件存在；四种导出解码由57覆盖。预算120秒，文件只写本轮报告目录，原生路径使用系统分隔符，不操作剪贴板或用户文件。
用例66：自产视频正常播放时直接打开DialogManager保存选项框，不初始化麦克风或分离模型；先检查四个单选项均可见、同属保存窗口、默认混音MP3且没有ComboBox/活动Popup，再用系统鼠标四次交替切换两组选择。每次停留至少1秒，核对全部选中状态、组内互斥和组间独立、保存框仍在且播放状态未变；取消后不得保存或停止播放。预算30秒。本用例将保存选择交互与模型、录音、编码隔离，不代替65的完整业务路径。历史下拉复现证据保留，但当前预期是不再创建该下拉窗口。
详细说明（防止假通过）：GUI所有步骤和关闭收尾完成后写“GUI sequence complete”。子进程退出0但缺少该标志，父测试程序仍判失败；事件循环提前退出也返回失败。人工核验需同时检查退出码、完整断言和收尾日志，日志正常退出后可能归档到用例目录下的日志子目录。开发中中断、超时及前置失败报告保留，不混入最终通过数。
2026-10-08保存链路修正证据：Windows x64 Release，65/53/58/57/59/63/32共7项、220条PASS、0条FAIL，报告在Rollback/reports/<ID>-save-delivery。65-synchronous-negative仅恢复旧同步浮窗事件路径，新事件寿命断言FAIL，证明不是只对新实现自证。早期原生下拉诊断中断及前置失败不算通过；当前未取得用户两次闪退的崩溃栈，不把风险修正写成所有闪退原因均已排除。不含全量、压力、Debug及其他平台。
详细说明（上述旧批次的覆盖边界）：旧65以setCurrentIndex选择格式并保存MP3，不能作为真实鼠标选择或整曲MP4已通过的证据。此前原生下拉复现退出0却没有最终完成标志，均按失败/中断保留，不计入本轮通过数。
详细说明（2026-10-08外部拦截）：本机360的safemon/Log/PopWndTrackerLog/pop-2026-10-08.log记录trial-crash/LumaPlayer1.0.exe在12:24:09被拦截，与用户进程日志截断同秒；LumaPlayerTest1.0.exe在12:49:42也被拦截，与66调试退出同秒。两者窗口类均为Qt5QWindowPopupDropShadowSaveBits，下拉宽318。调试未见对应未处理异常，裸QComboBox对照也退出。用户解除拦截后暂时恢复，但21:35:00新trial再次被拦截。当前将保存框两组下拉改为框内RadioButton，65/66预期更新为不产生该额外Popup，保留真实鼠标操作。不改音频或安全软件设置，不能保证第三方软件不会因其他规则终止进程。

三、素材规则
每轮由TestMediaHelper在报告根目录temp/fixtures自动生成scene.avi和中文 空格.avi，固定160×90、25fps、200帧、8秒，首秒红色、之后蓝色，48kHz双声道16位PCM。测试程序只读用户通过--video-dir指定的真实视频目录，当前层扫描、不递归、最多探测20个候选，每个探测预算5秒；真实视频不复制、不修改、不删除。合成素材不是对真实编码矩阵的替代。

四、运行命令
测试程序从本地构建输出运行。默认 Release 目录为测试 EXE 所在目录，Debug 为其 debug 子目录。可用 --release-dir 和 --debug-dir 指定含匹配播放器及运行依赖的构建目录。
在仓库根目录执行的定向检查示例：
lib/LumaPlayerTest1.1.exe --run specified --ids 35,55,58,64 --configuration release --video-dir "<实际只读视频目录>" --output "<本次任务报告目录>" --auto-exit
--output 指定本次报告目录，默认值为测试 EXE 所在目录。清理报告和自产素材时按本次运行归属处理。
指定瞬时用例：
LumaPlayerTest1.1.exe --run specified --ids 11,22,30,39,40,41,43 --configuration release --video-dir "D:/Backup/Downloads" --release-dir "D:/xueyelingshuang/lib" --output "D:/xueyelingshuang/test-report" --auto-exit
瞬时集合：
LumaPlayerTest1.1.exe --run instant --configuration release --video-dir "D:/Backup/Downloads" --release-dir "D:/xueyelingshuang/lib" --auto-exit
压力集合：
LumaPlayerTest1.1.exe --run pressure --configuration release --video-dir "D:/Backup/Downloads" --release-dir "D:/xueyelingshuang/lib" --auto-exit
--configuration可为release、debug或both；默认不勾选Debug。--release-dir必须含LumaPlayer1.0.exe；启用Debug时还必须提供LumaPlayerd.exe和匹配LumaPlayerTestd.exe。--job-timeout-ms只能调整看门狗，不改变通过条件。
单项诊断入口：LumaPlayerTest1.0.exe --mode case --case 49 --fixture "<Test自产8秒AVI绝对路径>" --output "<本次独立报告目录>"。GUI单项可省略--fixture，由main中的TestMediaHelper生成并完整写入；非GUI单项必须按其前提显式提供素材，不能把缺输入的早退当通过。正式四入口会统一准备本批素材和调度用例，优先复用，不要求保留旧fixture。
模型/运行库：LUMAPLAYER_ORT_RUNTIME指向当前平台ONNX Runtime动态库的完整文件路径，不是目录；LUMAPLAYER_VOCAL_MODEL指向UVR-MDX-NET-Inst_HQ_5.onnx的完整路径。默认与播放器共用路径解析，从测试 EXE 同目录加载 onnxruntime.dll 和 UVR-MDX-NET-Inst_HQ_5.onnx；无需设置环境变量。需要验证其他部署时可显式指向 common/LumaPlayer 根目录的相应文件，其他端不能复用Windows DLL。两工程version对Core使用same，由Core before准备本地运行资源，不向common发布。Qt5.5 x64及系统MSVC运行库须正确提供，旧壳扩展CRT冲突回归按第八节设置LUMAPLAYER_TEST_SHELL_RUNTIME。不从临时trial中取库或旧大模型。
完整性：除退出0、非空checks.json及所有条目PASS，须检查最终LumaPlayerTest finish result=0；GUI还须完成GUI sequence complete。用例49等legacy的内部逐项断言在各自文本报告，JSON条目可能只汇总该组，统计不能直接相加冒充多个用例。失败、超时、取消、未执行和前置失败单独记录。

五、判定和报告
2026-10-12构建后复制检查：Windows VS2013 Release x64实际Build退出0，0警告、0错误，PostBuildEvent完成脚本、iss、res及许可同步；源码/lib/common两份入口文件分别哈希一致。另只执行四种配置的PostBuildEvent，均在含空格的隔离输出路径逐文件比较脚本及全部资源/许可哈希通过，不将其记为四种配置完整编译通过。隔离缺源文件场景返回1，未复制setup.sh，不掩盖复制失败。version的原11条依赖命令及顺序不变，两个version及setup.sh语法检查通过；删除--prepare入口，打包成功/失败等待规则保持。CMake改为POST_BUILD，源码核对包括Linux图标、macOS.app外同级目录及入口LINK_DEPENDS；本机无CMake及其他平台环境，未实际运行CMake构建、Linux/macOS打包。本轮未改产品C++、未运行功能/压力测试或重建安装包，common已发布EXE原哈希不变；同步common脚本，lib由真实构建更新，不发布本轮重建EXE或DLL。构建与失败日志位于src/temp/LumaPlayerPostBuild-20261012，不新增稳定产品用例ID。
2026-10-12私有CRT当前验证：在独立stage使用新App/Test及common保留的21个DLL、模型/资源，加入官方签名的14.51.36247.0四份CRT；未覆盖common DLL。用例56三次完整执行：本地组18 PASS、旧14.34文件框CRT对照18 PASS、全缺本地组系统回退15 PASS，均退出0且真实非零音频模型流水线完成；ID21自产AVI并完成6 PASS。共两个ID、四次执行、57条PASS、0FAIL，不称全量或四个新用例。首次系统回退断言因斜杠比较失败，实际推理通过；修正测试路径标准化后重跑，旧失败记录保留。正式产品EXE另加载自产AVI，实际四份CRT均来自stage且正常退出0；无素材启动打开文件选择框的关闭超时探针单独记失败，不冒充正常关闭。安装脚本已无v14系统安装/注册表检测，四份只写{app}，真实打包通过，83842774字节；身份、符号及构建失败/修正见开发文档。证据目录src/temp/LumaPlayerLocalCRT-20261012，不执行新电脑安装/卸载、全量、压力、Debug、其他端或真人声学验证。
2026-10-12 SDK依赖打包历史验证（准备入口和v14部署已替换）：common中的13份Qt运行文件/插件和两份VS2013 CRT已按原哈希删除，v14官方安装器原字节移至tools/平台库。当时setup.sh语法、真实--prepare及源码/lib/common同步通过；无SDK环境覆盖时，common的Shell打包退出0，直接Inno IDE /cc编译同目录iss也退出0。65份原产品/SDK载荷及v14输入哈希不变，成品为101936786字节，SHA-256为FE6971E7FB91CB63A37D47BC412BCA1D8551F46028D6BF23C5A54D0FDBAFE757。显式缺Qt SDK、缺v14来源均返回1且不打开编译器，不从common/lib旧副本回退；日志在src/temp/LumaPlayerSetup-20261012的compile-sdk-runtimes.log、missing-qt-sdk.log、missing-v14-source.log。不新增用例ID，不重编产品C++，不运行安装/卸载或功能回归；Linux/macOS未实测。
2026-10-12 setup.sh首轮历史验证（本地输入方式已替换）：源码shell语法、VS工程/XML登记、源码与lib/common脚本哈希通过；原version的11条依赖调用分别用替身记录检查，真实--prepare完成lib输入归集，不冒充实际重编依赖。当时common完整本地文件集在无效SDK路径下打包成功，中文/空格移动目录也成功，成品身份与当前相同；该轮“无需SDK输入”的结论不用于新版。未知参数、部署副本--prepare、缺主程序、缺编译器返回非零；缺本地Qt最初遇到Inno交互错误窗口，补Shell预检查后返回1，旧包不变。日志为同临时目录compile-common.log、compile-relocated.log、compile-common-final.log、missing-local-qt.log等；交互失败单独保留。Linux/macOS只模拟分派并验证缺工具失败，未实际编译deb/dmg。未运行C++重编、功能/压力测试或安装；真实共享lib当时没有应用EXE，隔离文件集打包不是VS编译通过。
2026-10-12压缩参数检查：沿用66项原安装输入，核对源文件SHA-256不变；实际相同输入ZIP-9为105.50 MiB，原安装包97.93 MiB。调整大模型顺序、允许v14安装器压缩并将匹配长度设273后，Inno IDE分别编译64/128/256 MiB字典，均退出0且成品非空，大小分别102060894/101940891/101936786字节；保留实测最小256。再运行正式Shell入口，common安装包退出0生成，大小及SHA-256与256候选一致，身份见开发文档。未运行产品安装/卸载、自动提取验证或App/Test功能/压力测试；不能把旧文件集启动结果冒充新包实机安装结果。对比结果和日志在src/temp/LumaPlayerInstaller-20261012/compression-results.json、compare-full-zip9.log、compare-common-zip9.log、compile-compression-final.log；大体积ZIP、候选包及一次性iss验证后删除，不增加稳定产品用例ID。
2026-10-12旧Shell入口历史检查：当时打包安装包.sh语法检查通过；从仓库根、无QTDIR和INNO_COMPILER覆盖执行，默认选中本机Inno7 IDE的/cc入口，实际打包退出0，同级生成102690217字节安装包，身份见开发文档。显式缺失编译器退出1；显式指定本机校验失败的ISCC退出1，并提示失败，已有成品哈希不变。当时Linux分支只报不支持；现已由setup.sh的原生打包分支替换，不以历史检查证明新实现。本机.sh关联Git Bash已核对，不修改关联；未实际鼠标双击、不运行成品安装器。日志在src/temp/LumaPlayerInstaller-20261012/compile-shell-default.log、compile-shell-missing-compiler.log、compile-shell-iscc-failure.log、compile-shell-unsupported-host.log；不增加产品用例ID，不重跑App/Test功能或压力测试。Shell、iss及安装包本身不纳入产品安装文件。
2026-10-12安装脚本默认路径修正检查：仅改Qt/VS2013构建输入的默认定位，不改安装文件集或产品源码。官方Inno6.7.3在清除QTDIR且不传/D路径参数时/O-编译退出0，再清除VS120COMNTOOLS时退出0；显式指定不存在的QtDir退出2，未悄悄回退。日志为src/temp/LumaPlayerInstaller-20261012/compile-gui-default.log、compile-gui-no-vsenv.log、compile-gui-missing-qt.log。旧安装包哈希不变，未重跑播放器功能、压力测试或真实IDE操作；本机Inno7命令行DLL校验失败单独记录，不算路径验证通过，也不绕过校验。
安装验证证据保留边界：首轮compile-package.log、payload-files.json、payload-module-paths.json、payload-smoke.log及fixture-source报告保留；临时编译器、展开的payload及一次性脚本验证后已清理，不作为后续运行入口。安装包和正式setup.sh/LumaPlayer.iss、官方v14再发行包保留；下一轮按开发文档先准备lib或发布目录的本地运行输入，再执行setup.sh，不能引用已删除副本冒充可重复入口。
2026-10-12安装脚本首轮验证：LumaPlayer.iss只打包播放器，App/Test继续共用common/LumaPlayer，Test及其符号/文档不进入安装包。官方Inno6.7.3完成无输出检查及实际编译，缺失v14再发行输入时按预期退出2；该轮本机Inno7 ISCC校验失败单独记录，不绕过校验，不代表IDE入口也失败。按脚本Files清单复制并核对65份安装文件，v14作为另1份临时安装输入，未携带Test/日志/PDB/7z。用既有正式Test ID55和随包Qt DLL/插件生成本轮新fixture，1项通过；随后清除Qt相关环境及SDK PATH，实际播放器从临时文件集加载30个必要本地模块（含21个产品DLL、Qt/CRT及窗口/音频插件）并正常退出0。日志/文件身份在src/temp/LumaPlayerInstaller-20261012的compile-check.log、compile-package.log、compile-missing-runtime.log、payload-files.json、payload-module-paths.json、payload-smoke.log；产物身份和使用方法见开发文档第十节。该验证未运行产品安装器，不覆盖新电脑完整安装、v14权限取消/失败、重启、升级/卸载、其他四端或真人声学质量；不增加稳定ID、不把复制文件当作已实机安装通过。
删除后复核：旧common/LumaPlayerTest不存在时，再从common/LumaPlayer运行相同35/55/58/64四项，不传--release-dir并取消ORT/模型环境覆盖。4项、44条检查全部通过，0FAIL/取消/未执行，父及子进程退出0；报告src/temp/LumaPlayerDeploymentMerge-20261012/reports-after-removal/report.json。证实当前测试不依赖旧部署目录；属于同四项的重复执行，不增加唯一ID或与其他批次检查数混算。
2026-10-12部署合并检查：运行common/LumaPlayer/LumaPlayerTest1.0.exe的35、55、58、64，未传--release-dir且取消ORT/模型环境覆盖。默认播放器路径正确为common/LumaPlayer，4项瞬时、4个子进程全部退出0，44条PASS、0FAIL/取消/未执行，3.3秒；父报告FINISHED。报告src/temp/LumaPlayerDeploymentMerge-20261012/历史批次report.json（原始报告已清理），批次20261012-032030-856，fixture由Test生成；正式播放器另直接加载自产AVI，21个本地DLL均来自共用目录，正常退出0，日志player-smoke.log。本轮仅迁移部署及文档，无C++修改或重新构建，Test/库/模型/符号原字节不变；不重跑全量、压力、Debug、其他端或真实声学检查。
2026-10-12依赖接入正式回归：运行原--run specified入口，Release x64 ID为1、3、4、5、6、11、13、14、15、16、18、22、24、28、30、31、32、39、40、41、43、49、50、54、55、56、57、58、59、61、62、63、64、65、66、67。36个唯一瞬时用例、36次子进程作业全部通过，481条汇总PASS、0FAIL/取消/未执行，74.5秒；父报告FINISHED，父及各子进程退出0，无看门狗超时或崩溃。覆盖KissFFTCpp正逆变换和错误边界、Core/C接口、播放/跳转/AB/倍率、窗口/弹窗、真实小模型分离、移调/增益、MP3/MP4编码解码、整曲导出和失败/取消保护。
详细说明（输入与身份）：实际测试程序为src/temp/LumaPlayerKissFFTRelease-20261012/stage/LumaPlayerTest1.0.exe，SHA-256与第一节正式程序一致。stage由新App/Core/Kiss/Test及正式播放器保留的19个DLL、karaoke资源组成，避免用全套新基础DLL掩盖增量部署不兼容。真实媒体目录为用户桌面，只读选中1085303541_nb3-1-16.mp4，8秒AVI fixture由Test生成；显式ORT环境值为stage/karaoke/onnxruntime.dll的完整文件路径，小模型同目录。报告为该临时目录历史批次report.json（原始报告已清理），批次20261012-002824-046，单项证据位于历史批次reports（原始报告已清理）该批次；正式登记和独立预期未改，不把执行结束当作通过。
发布后部署复测：直接运行common/LumaPlayerTest的55、58、64，取消LUMAPLAYER_ORT_RUNTIME及LUMAPLAYER_VOCAL_MODEL环境覆盖，--release-dir指向common/LumaPlayer。3项全部通过、37条PASS、0FAIL/取消/未执行、3.0秒；报告为上述临时目录reports-deployed/report.json，证明当前Test默认karaoke查找及正式部署组合可用。三项是主批次已有ID的重复验证，不计为3个新增用例。直接运行common播放器加载自产AVI，21个产品DLL均来自common/LumaPlayer并正常关闭退出0，日志deployed-smoke.log；GUI测试编入的App源码不替代这项直接核验。
验证设施与符号：--mode self-pass实际退出0，--mode self-fail实际退出7，检查成功/故意失败出口；对应报告为self-pass-checked、self-fail-checked，不计入产品用例。播放器和Test分别发布17份匹配PDB的7z极限压缩包，各自GUID/Age、完整性及解压哈希通过；保留实际未变DLL旧符号，五个FFmpeg vendor匹配PDB历史缺失仍未补齐，身份见产品开发文档第十节。
详细说明（本次范围）：KissFFTCpp/Core/App/Test均经原工程Release x64重建及正式依赖准备入口，源码/工程文件哈希不变，已有上游C4267和C4251警告保留。没有执行全量、压力、Debug、Win32、其他四端SDK、物理麦克风插拔/耐久、真人听感或声学往返延迟测量；不能据此宣称无bug、无竞态、全部K歌声音质量已验收或商业分发合规。本次报告、自产素材、备份、符号展开和构建日志在上述任务临时目录，不是正式测试工程的新入口，也不恢复已结束的历史工作流。

2026-10-11 FFT接入定向验证：VS2013 x64 Release DLL、Release静态LIB、Debug DLL及CloudRebuild正式KissFFTCpp依赖入口构建通过；上游kiss_fft.c既有C4267保留，不称零警告。隔离执行当前ID55的同一测试函数体，链接新Release KissFFTCpp.dll和实际KaraokeSpectrum.cpp，15条PASS、0FAIL，进程退出0；双声道内部重建最大误差7.45058059692e-9。测试调用方为MD，库为MT，内部计划和工作区均在库内释放。临时验证入口为src/temp/LumaPlayerDependencyLayout-20261011/verify55.vcxproj及stage/verify55.exe，不代替正式version入口。
详细说明（2026-10-11当时范围）：直接cl临时入口曾发生编译器内部错误，改用MSBuild v120工程后构建和验证通过，未改变产品算法或测试预期。共享include/lib其他依赖当时未齐，不为隔离验证恢复其他会话依赖；该阶段未重建或执行完整App/Core/Test、未进行模型分离/GUI/录音回归、压力、Win32或其他四端验证，common二进制及符号未发布。15条为ID55子检查，不冒充15个稳定用例或官方runner完整批次；2026-10-12的正式重建、相关回归和发布见本节开头。
2026-10-10枚举注释补充及发布：TestCaseId的67项逐一说明对应测试目标，TestCaseType的2项区分瞬时和压力；含App/Core在内的14个枚举280项注释检查通过，8份头文件代码token与本次修改前一致。稳定ID、用例登记、预期和执行逻辑未改；按用户随后授权重新编译Core/App/Test Release x64，均0错误/0警告；178份源码及工程登记在构建过程中哈希未变。只改注释，依用户要求不重复运行功能测试，不将下述旧批次算作新测试结果。已增量发布产品EXE/Core及匹配符号，其他19个DLL不变，正式程序实际加载部署目录20个DLL、创建窗口并正常退出0；这是发布启动检查，不增加功能用例通过数，Test EXE未发布。
2026-10-10规范整改最终回归：Core、App、Test的VS2013 Release x64串行构建通过。使用官方--run specified入口选择1、3、6、9、10、11、12、18、22、24、28、30、31、32、36、39、40、41、43、44、45、46、47、48、49、50、51、52、54、55、56、57、58、59、61、62、63、64、65、66、67；41项瞬时全部通过，483条汇总PASS、0FAIL/取消/计划项未执行，80.6秒。最终批次为src/temp/LumaPlayerCodeStandards-20261010/reports-final/历史批次20261010-125254-206（原始报告已清理），父报告FINISHED/退出0，41个子进程全部正常退出0且有finish result=0；legacy内部条目另记，不与483混算。模型56/58/65真实使用客户端小模型，57/61/64实际编码并解码，保存链验证真实输出、整曲预期和取消保护，不把存在文件当作有效成品。素材为Test自产AVI/WAV，无真人声音录制或用户视频写入。
详细说明（失败和重测）：最初受限环境批次33通过、8失败（22、28、40、41、44、63、65、66），日志含声卡格式拒绝及桌面输入命中失败，不能计通过。没有改业务断言或安全软件；在可访问桌面/声卡环境重测41/41通过，注释收尾并重建后又以同样41项确认最终版本，最终统计仅取上述最终批次，不合并三批检查数。初次构建发现新导出类缺头包含及测试先包含C头导致导出/导入宏顺序冲突，补包含和统一API入口后构建成功，失败日志保留。
详细说明（产物和限制）：该回归批次Test SHA-256为3AD86E3DA8AEDEF3CB8C9DB3731F321A5F79A16122B513E98F5194B044DBA405，实际运行stage与当时Core/App组合；对应日志为build-*-verified.log，Core/App身份见产品开发文档。174份维护源码的编码/空白检查通过，88份头文件的声明和成员注释检查未发现遗漏；公开接口及指定基础库代码token不变。第三方KissFFT既有C4005/C4267警告保留；不称零警告、无bug或无泄漏。未做Debug、压力、全量、其他四端编译、硬件插拔/耐久或真人听感；该回归完成时未发布，随后枚举注释补充后已重新编译并发布产品EXE/Core及符号，未发布测试EXE、未重跑用例。现已结束工作流并删除原始报告、日志和试运行产物，上述路径仅作历史批次标识，不再是可读取证据。

2026-10-10错误返回定向验证：构建Core和Test的VS2013 Release x64通过，Test同时编译实际App界面和KaraokeJob源码；未单独构建或发布产品EXE。最终67、36、54、57、61、56、12、47、48、51共10个瞬时ID完整通过，checks.json共109条PASS、0FAIL，各进程退出0且记录finish result=0，legacy内部断言另记不混算。56实际执行客户端小模型，57/61实际编码并解码MP3/MP4，67检查错误诊断、越界/溢出、零长度空指针、失败后内容保留和取消不创建成品。此次不是全量、压力、Debug或其他端验证；磁盘耗尽、实际OOM及真人听感未测。报告在src/temp/LumaPlayerErrorPolicy-20261010/reports/<ID>-final，正式common二进制未更新；初次构建生成了lib/LumaPlayerCore.lib，没有修改shared include。
详细说明（构建身份）：后续复编遇到共享FFmpegCpp导入符号缺失及MT静态基础库与MD测试程序冲突，没有修改其他会话的库或绕过链接校验。从此前暂存DLL的实际导出表在本次imports中生成对应导入库，以临时verification.props固定链接目录和ImportLibrary，Core/Test最终复编成功后重跑上述10项；这些材料仅为隔离验证，不是正式version发布规则。最终stage/Core SHA-256为F5E2D36AF9E68BA269DE64F1A6513B3B1E73F44E31F92595DDF840E0314FB9C8，stage/Test为AE3C334BAF9EA9BFD8EF79323C1E247B8BD982B09CEE2A5DC789A5ED5F9D6A47。正式配置从源码全量重建仍需保证同一MD/MT和DLL/静态依赖配置，不拿暂存库掩盖共享目录冲突。
详细说明（未通过项）：22在button pauses处超时并退出1，日志含音频格式前置错误；同一Test配旧common Core再次执行也在此失败，不能断言根因已确定。58完成真实GUI分离、安装伴奏及原唱/伴奏切换10条检查后，在保存选项模态步骤未完成，由本次150秒看门狗终止自建进程；保存和取消原子提交链未完成，整项不能记为通过。上述10条不并入109条完整通过统计。本次不以已有历史全量结果替代新增版本验证，也不把看门狗终止记为程序自发崩溃。
父程序按子进程退出码、正常退出、checks.json完整性、每条断言状态、超时和取消综合判定。报告根目录生成测试报告.txt和report.json，reports/保存每批次结果、process-output、checks、日志和截图，temp/保存中间文件与自动素材。通过必须同时满足所有断言为PASS且子进程正常退出；失败、取消、缺素材、未执行都不能算通过。修复后必须新建批次，旧报告不能替代新版本证据。

2026-09-21 r4实测：最终批次20260921-SeekAudio-r4-final共21项瞬时全部通过（5、9、10、11、12、14、15、16、22、23、24、26、27、28、30、31、32、37、39、40、41）；用户桌面指定MP4的22/40/41另通过，证据20260921-r4-user-final-*。前一批20260921-SeekAudio-r4通过21瞬时及ID17退出竞争压力项，不能记为22项瞬时；未跑长时间压力、全量或产品Debug。Sonic8个Windows库及FFmpeg静态LIB的构建/核对证据在20260921-r4-sonic，不计入产品用例数量。以上目录均位于common/LumaPlayerTest/reports，未将本轮试运行认定为用户验收或正式发布。

六、用例维护要求
本次待运行覆盖（2026-12-03，不计为已实现或已通过的新用例）：
1. 4K与显示：连续播放、暂停、定位、倍速、AB、缩放/全屏交错；验证输入响应、最新显示帧与原图配对、CPU/帧率/内存有界，损坏视频明确失败。精确预览及裁剪不被实时丢帧门槛影响。
2. 队列与退出：预览合并、满队列拒绝、未提交就关闭、完成先于唤醒、通知失败、Uninit暂忙、最后生产者晚到。已接纳请求每个仅一个终态；拒绝请求无伪成功，无回调访问已析构对象；初始化/完成唤醒失败下次Poll仍能收取。
3. 账户与服务：无网关、握手失败、断线恢复耗尽、手动重连、旧代/重复通知、跨产品过滤，缓存版本必须显示最终离线和撤权；服务32请求与256在线通道分别验证，不以容量数增加证明负载通过。逐实际请求记录终态延迟，线程停止后检查资源收敛。
4. 用例70使用枚举结果构造一支或三支麦克风，检查控制窗固定尺寸、默认关闭麦克风、加减按钮等大与显示条件、移除中间行不丢失设备、同一非模态录屏框的红色停止按钮和防止重复提交，并验证播放器交互、重复点击相机恢复焦点、鼠标移入黑色视频区、主窗口获焦或系统提升主窗时，重叠处实际显示并命中录屏窗、窗口直角与外阴影、播放器最小化时录屏窗与倒计时的原生可见性、倒计时字形与底板的实际渲染颜色及停止操作、倒计时期间唤回和关闭重开。用例还验证取消保存只删除本次暂存录像，同一控制窗可保留设备并启动独立的新任务，确认覆盖可替换已有视频，未授权、提交失败或选中暂存录像自身时保留文件，写入成功后由原播放器窗口还原并打开成片。录屏实机检查包括全屏/方框、负坐标显示器、不同DPI、奇数选区、独立空心选框移动及四边四角缩放、切换全屏后选框隐藏、单屏隐藏显示器行、多屏可选、标题拖动、固定尺寸、三秒倒计时取消、重复点击、录制停止后系统保存框显示在录屏窗前、补齐后缀时也要确认覆盖、目标被占用时提示后返回选名并能将同一次录像另存、取消后保留选区和设备、原位开始下一次录制，保存后在原窗口播放实际录出的MP4、关闭中收尾、文件框嵌套事件循环、显示器移除和权限丢失；系统声音关闭及耳机/扬声器回环、麦克风默认关闭、单设备隐藏加号、最多三路不同麦克风混音、只录麦克风、全部关闭、热插拔、静音、缓冲溢出均需实际设备验证。
5. PNG：暂停和播放时保存真实已绘制原帧，与待显示新帧区分；文件取消、空媒体、换媒体在途、一像素素材、目标已存在、提交名称被占用、写盘失败不覆盖原素材或假成功。
6. 源裁剪：AB均无、仅A、仅B均全片；完整AB严格覆盖[A起点,B结束)，音轨和画面一致；比较原像素矩形、偶数输出、0起点、末帧、长GOP、60fps/VFR、无音轨/短音轨/音频间隙。播放倍速及K歌效果不改变直接取源结果，取消不留下伪成品。
补充：GUI忙时输出队列最多两帧；暂停前最后一帧最终能显示，连续开关媒体超过固定池容量仍可打开；缩放版本与截图原图配对。请求被拒绝不重复提交，完成回执顺序不丢失；NetExecution已有进展不固定休眠，连接恢复和结束时回调无悬空。目标编译分别验证六端及Linux arm32/arm64原子链接，基准记录2K/4K的实际帧率、GUI响应、音画同步、CPU/内存和网络请求尾延迟。本轮以上全部待运行，没有性能改善的实测数值。
7. 资源和平台：反复开关设置、设备枚举失败、任务投递失败、录制中关闭、磁盘满、编码器缺失、提交rename失败后临时成品可恢复。需分别覆盖Windows、Linux x86和ARM的原生捕获；Linux缺PulseAudio/.monitor源、缺XCB和Wayland无授权源应明确失败。Android/iOS/macOS新SDK仅有宿主源契约，真实授权适配缺口不计为通过。宿主源还需覆盖空/错版本、首帧超时、撤权、音频短读/越界结果、open失败仍关闭一次。
测试工程仅同步本次App文件和网络接口引用，尚未新增上述全部自动用例，也未运行原67项。后续获准编译/测试时再登记稳定ID及逐项证据，不能从本清单推导测试已完成。

新增或修改功能时，先在本文登记受影响ID、正向/反向场景、预期状态、超时和素材条件，再修改TestCaseRegistry及测试实现。Core覆盖成功、非法参数、边界、取消、重入和释放；GUI覆盖真实输入、状态保持、命中和失败收敛；压力用例说明持续时间及停止条件。测试不能先写业务内部状态伪造成功。
详细说明：GUI的move必须同时移动系统QCursor，因为播放器按真实鼠标位置判断键盘作用区域。拖动从按下后超过QApplication::startDragDistance才成立，不能继续用“按下立即进入拖动”的旧断言。LegacyTests通过CSystem跨平台文件接口写UTF-8路径的报告，必须检查打开、完整写入和关闭结果，报告失败不得返回通过。

本轮最终回归：历史批次staged-final02（原src/temp/LumaPlayerLibraryReuse-20260929/reports下），Windows x64 Release指定3、6、11、12、18、22、23、24、26、27、28、29、30、31、32、33、36、37、39、40、41、43、44、45共24项瞬时，24通过、0失败、0取消、0计划项未执行、压力0项，34.3秒。剩余21个目录用例未选，不算通过；未做Debug、全量、压力17或长时压力。2026-09-29按用户结束工作流指令清理原始报告，本文保留执行结论，不再将该路径作为现存证据入口。
本轮设施和失败记录：最初LegacyTests自动释放句柄使用void导致VS2013编译失败，改成实际不透明句柄类型后重编通过。首次受限环境9项中44因音频设备不可访问失败，在真实桌面权限下完整复测通过，没有放宽原断言。随后24项通过但截图发现浅色标题，补强ID32实际颜色检查后确实失败；诊断QSS为空类名选择器，补ControlBase初始化及标题背景/文字设置，最终24项才作为本版证据。中间失败批次和截图已随工作流结束清理，失败结论保留于此，不冒充通过或计入最终批次。45覆盖报告实际写入失败，父程序也实际识别并汇总32/44失败；不声称本轮覆盖了所有看门狗/取消/崩溃注入分支。
本轮程序与部署边界：测试EXE曾在src/temp/LumaPlayerLibraryReuse-20260929/stage/test运行，未覆盖common/LumaPlayerTest里的旧EXE；运行时PATH及QT_PLUGIN_PATH指向本机Qt5.5.1 x64安装。该目录沿用拟发布产品依赖，另因测试报告API使用本轮CSystem.dll。实际产品stage/product及common/LumaPlayer各自用保留的旧CSystem.dll独立启动验证，记录所有15个加载模块哈希、正常播放画面/音频初始化及退出0。用户未亲自试运行本版，听感、系统文件/目录选择器取消及测试工具输入/提示交互人工未测；不把自动GUI检查记作人工验收。本轮工作流已结束，隔离测试程序、报告及自动素材已删除，正式测试源码、本文及include/lib保留；common旧测试EXE不代表当前45项实现，后续测试应构建并核对匹配版本。
用例6补充：独立预期默认倍率范围100至5000；默认倍率6000、非法尺寸配置均拒绝。不能沿用旧3000上限，也不能从实现取值再断言自身。自定义上限INT_MAX并打开带音频素材后，请求音频变速器不支持的倍率必须失败，失败后倍率和暂停状态保持；极大音频预写配置配合5倍播放仍有真实视频帧输出。用例3增加错误文本空缓冲、单字节、截断和完整复制边界，返回长度始终包含终止符。
用例37补充：QtControls菜单项四方向padding分别生效，负值归零；不能以margin替代。首次显示前设置样式必须生成.Menu::item有效选择器，不能只检查属性文字而接受空类名选择器。关于框关闭按钮由可访问名称定位，保留真实点击和像素检查，不依赖自绘图标同时存在一份文字。
用例44：加载确定性素材并暂停，按下进度条但不跨拖动阈值，发送FocusOut或WindowDeactivate，再释放，预期没有新Seek、无残留按下/拖动/临时目标。真正拖动后丢焦点则提交最后目标并保持暂停，旧预览不能继续发送。再次按下轨道后加载同一素材模拟换视频，旧释放事件不能给新媒体提交Seek，待新媒体正常就绪后确认无残留。通过真实按下、移动、释放及焦点事件检查状态和请求序号，不直接写被测手势字段制造通过；单步4秒、整项30秒。
用例45：独立临时空目录下，预填上次媒体路径后重新prepare，必须返回未找到视频且不能报告成功；取消准备返回取消，失败不发布半成品输出。Legacy报告写到不存在的父目录必须失败，写到有效中文路径成功并能读回检查文本；JSON报告写入无效目录必须增加失败数。无需系统声卡、真实视频探测或新增工作线程；整项30秒。测试渲染器必须比Core活得久，包括异常退栈，不能仅靠成功路径显式uninit保证安全。

用例32补充：每次打开前将帮助框宽度临时设为奇数，驱动真实DialogManager模态框创建；预期实际宽度向上取偶，标题栏从窗口(0,0)开始填满全宽，标题高度为偶数；DialogBase关闭主体描边、外阴影启用且扩散级别为2，命名阴影窗口可见且外廓大于弹窗。抓取真实窗口图像，顶边左右角像素须与标题中央像素一致，以检测外缘描线；标题中央背景须等于配置的半透明深色叠加正文背景（通道取整容差1），标题文字须保持配置浅色，不能用整条错误颜色通过铺满检查。校验标题文字和关闭按钮两侧内缩均为(titleHeight-buttonSize)/2、关闭按钮垂直居中，版本行左边距及相对产品标题/正文间距保持原布局。第一轮由确认按钮关闭，第二轮由标题叉关闭；测试恢复Config原宽度。超时沿用15秒单步预算。

用例39：程序合成2秒、48kHz、16位、220Hz反相双声道PCM；倍率0.1/0.5/1/1.5/2/3/5分别整段和257帧分块送入实际FFmpegCppAudioTempo。预期两种分块的样本完全相同，时长与输入时长除倍率相差小于50ms；剔除首尾各50ms后频率误差小于8Hz，相邻样本最大跳变量小于1800，声道反相误差不超过2。反例包括未初始化、无效采样率、0倍率、空样本；重建后无旧输出。另经真实Core解码播放1/2/5倍各400ms，要求实际提交PCM折算330至700ms，发现高倍速音频欠供；这不是声卡声学测量。保留旧440Hz及溢出断言，旧ID11的整段尾部时长误差限5ms，不再把每个解码包输出帧数严格相等当作流式算法契约。超时30秒。
用例15补充：同步播放AB无设备pause/flush/resume往返；播放Seek替换旧PCM，flush增加一次但pause/resume计数不增，并等待后续真实帧。两条带独立ID的异步AB请求均需收到成功完成通知，25fps素材端点独立预期为[32000000,52400000)，不能用入队成功代替提交完成。
用例22补充：单击画面经系统doubleClickInterval判定后播放；双击发送完整首次按下/释放、间隔（不超过80ms）后的双击和第二次释放。持续观察至系统双击间隔再加150ms，播放双击始终Playing，暂停双击始终Paused且实际帧不推进；窗口必须真正切换，定时器不能残留。30/31也复用完整双击序列，继续覆盖最大化、图钉和Esc。
用例40：1/2/5倍各先按住轨道不移动200ms，要求仍播放且未进入拖动；释放才定位。分别点时间轴1/4和1/2位置，从输入观察到后续画面已越过目标80ms，临时拖动/目标状态清除且Core持续Playing，不出现Paused；每次小于800ms，不只检查曾出现目标帧。每个倍率再间隔20ms连续点两处，要求最终目标及播放意图正确，无中途Paused。23仍独立检查超过系统移动阈值后才进入暂停预览及最终准确定位。可用--mode case --case 40 --fixture指定只读真实视频。超时30秒。
用例41：播放2倍时通过右键菜单设置A、B并再移动A，验证实际端点与像素映射位置一致（容许100ms帧边界误差），始终Playing、实际帧观察最大间隔小于200ms；每项小于800ms。菜单用100ms定时器选择，耗时及最大帧间隔含这一观察间隔，不冒充逐帧声学精度。然后提交A紧接清除，观察800ms确认无迟到端点。暂停5倍时右键依次设置A/B，验证真实端点、暂停状态及最终定位完成；每项小于800ms，然后点击播放，800ms内有后续真实帧。竖线预绘不能满足断言。26/27保留播放中菜单和暂停取消菜单语义，10/28保留逐帧编辑。超时30秒。
用例42：针对20260921_020329崩溃补充组合回归。播放时实际菜单设置A=时长1/10、B=时长1/3，画面区域连续12次Ctrl+上调整至2.2倍；随后分别以2.2、0.7、5倍点击36%、79%、54%、45%、87%、45%、39%、6%位置，每次至少继续解码播放700ms，要求新帧、保持播放且不报错/崩溃，最终正常关闭；总预算90秒。使用真实视频补测H.264多线程解码，合成AVI不能替代该覆盖。未执行不记通过，崩溃前部分断言通过不代表整项通过。
用例43：测试程序先按既有规则生成scene.avi并经GUI加载。待Core进入Paused或Error稳定状态后，通过LumaPlayerVideoRender::openVideo发布受控尺寸并调用fitWindowToMedia，不生成或解码大分辨率像素。动态读取当前完整屏幕尺寸及Config半屏比例，分别测源宽高为屏幕2倍、源宽为4倍而高为屏幕高、源宽为屏幕宽而高为4倍，以及小于半屏的尺寸。前三项独立预期：绘制宽高均不超半屏，受限边达到对应上限、另一边按比例更小；长宽比误差仅允许最终像素取整。所有情况均要求绘制画面中心与屏幕中心误差不超过1像素，窗口最小尺寸仍有效；小视频不放大。随后检查该普通窗口尺寸可最大化、进入全屏并按Esc恢复目标，不改变图钉状态。此白盒尺寸策略用例不代表超高分辨率解码、显存或编码兼容性测试。超时30秒。
用例35：先验证日志关闭时Core仍能打开素材且不输出媒体诊断，再启用日志执行打开、2.2倍、设置AB和跳转。检查媒体路径、目标30000000、倍率2200、25fps素材实际AB范围[10000000,20400000)、构建标识、实际帧边界及tickMs。连续31次snapshot仅产生1～2条采样记录；只读取本次短测试的*.0.log分段，不把同内容主日志别名重复计数。每次新目录执行，失败不能沿用旧日志通过。
r5诊断验证：最终Release产物ID35/40/41共3项瞬时全部通过；上一批final的35因主日志重复计数失败，不记通过。此前原r4产物的真实媒体42及临时完整堆验证分别通过；不能当成最终r5重测，也不能证明偶发崩溃已修复。上述批次报告已在结束工作流时删除。未扩大长时压力、全量、Debug或跨平台范围。
发布后健康检查：common/LumaPlayerTest/LumaPlayerTest1.0.exe使用实际common目录依赖执行ID35，进程退出码0，7项断言全部PASS；该批次报告已在结束工作流时删除，结论以本条和产品开发文档为准。原report.json受既有中文编码输出影响不能由PowerShell完整解析，但逐项检查输出和程序退出码有效；不扩大为全量测试。发布同步了本轮变更的LumaPlayerCore.dll和FFmpegCpp.dll，避免测试EXE与旧接口不匹配。
2026-09-27本轮结果：Release x64最终批次ID43执行1项、通过1项。四种源尺寸场景（屏幕同比超大、超宽、超高、小素材）均满足预期；居中、最小窗口约束、最大化、全屏、Esc恢复及还原窗口断言全部通过。尺寸通过渲染器受控格式通知验证，不代表真实高分辨率解码。ID31另一次执行通过；后续重跑在“准备暂停”前置失败，日志报告当前音频设备不支持48kHz双声道16位PCM，未进入图钉/全屏断言。ID30基线两次也在相同音频前置失败，不能算作窗口断言失败或通过。ID43开发期曾有两批测试程序双击合成事件误开文件选择器并超时；修正测试动作后最终ID43完整通过，失败批次不计通过。正式增量发布只同步LumaPlayer与LumaPlayerTest两个EXE，未更新依赖DLL；对应符号包只替换目标PDB并以LZMA2 -mx=9压缩，归档完整性及PDB GUID/Age匹配通过。未执行Debug、压力、全量、其他平台、手动高分辨率素材验证。
Sonic接入验证：39继续经FFmpegCpp公开API验证真实流式音频；tools/sonic中8个Windows架构/CRT静态库另做dumpbin架构和CRT核对、实际链接与反相PCM变速冒烟，不冒充8个正式产品用例。Linux脚本尚未实机验证。相关正式报告区分瞬时/压力分类：17为退出竞争压力项，不因执行较短改称瞬时。
听感边界：纯音、反相、分块一致性及PCM供给通过，只能证明所测性质；真实人声、音乐、声卡欠载和设备延迟须试听/实测。不得因此宣称与抖音或浏览器主观音质完全一致。

七、构建、发布和边界
按src/LumaPlayerTest/version_release.sh准备依赖，再用MSBuild12构建Release x64；Debug使用version_debug.sh和Configuration=Debug。发布只同步本轮实际变化的程序或库，不因测试文档变化复制全部动态库；PDB必须与对应PE核对GUID/Age后单独以7z极限压缩。Qt官方库、插件和MSVC运行库由运行环境提供。当前仅验证Windows x64；Linux/macOS、32位、完整VFR/编码矩阵、主观画质和长时稳定性需要另行验证。

八、K歌功能用例（2026-10-03）
执行口径：下面区分用例职责和本轮证据，不把登记等同执行。测试素材由Test生成；53访问实际设备但增益为0、不保存麦克风音频，其余新增用例使用合成音视频。模型用例需本地已授权模型，不下载、不上传用户素材。
2026-10-08小模型轮最终证据：src/temp/LumaPlayerCorePortable/reports下portable-isolated、small-model、small-model-cpu、small-model-gui、small-model-song、portable-neighbor批次；15个唯一瞬时ID（22/39/49/50/53/54/55/56/57/58/59/61/62/63/64）、17次执行、checks.json共302条PASS/0条FAIL，均核对最终result=0及退出0，legacy内部断言另见同目录文本。56分别实际使用DML与CPU运行时；58额外只读用户指定桌面视频，283.966667秒分离并安装伴奏11543ms。没有全量、压力、Debug或其他四端构建证据；主观音质未验收。
详细说明（本轮未通过项）：portable-desktop-66只有9条检查后退出0且无收尾，360在20:52:23记录对该新Test路径的Qt下拉窗拦截，不能记通过，65完整链本轮未完成。没有修改安全软件或用程序化setCurrentIndex冒充真实下拉。开发期55相位断言错误、53/63沙箱权限失败、共享静态库MD/MT冲突及首次启动探针退出码为空均保留记录，修正后的相关最终批次通过，不把这些失败混进最终通过数。Windows纯C头另经GCC语法检查通过，不代表Linux编译；新增目标SDK CMake入口仅静态审查，需SDK环境再配置、编译与全量对象链接。
46 时间线：保留通用分段工具的前缀、跳过、覆盖和变速映射回归，不把其历史可变倍速规则当作当前播放器录制规则。47 PCM轨：验证实际样本、分块、越界、容量失败不改旧状态；新增8秒歌曲固定2倍输出4秒、首尾补静音、真实采集计数、回录不移动后续段、拒绝不同倍率及非法总时长。48 C ABI：未初始化、初始化、写入、读取、清理生命周期。
49 移调：Windows先通过现有CSystem::processMountDll核对当前进程已加载SoundTouchDLL.dll（Debug为SoundTouchDLLd.dll）及avformat-60/avcodec-60/avutil-58/swscale-7/swresample-4五个DLL；任一缺失即失败，不以文件存在或构建配置文本代替实际模块。随后合成220Hz，-7/0/+7半音频率接近220*2^(n/12)，时长不变，越界拒绝，Core命令真实完成。另生成左右不同的多谐波连续音频，逐一验证-7至+7共15档在1.1倍下整段/257帧分块输出一致、时长、内部10ms窗口非静音、无削波或大幅采样跳变；不以这些数值断言代替真实音乐试听。该legacy入口直接运行须传有效--fixture，否则前置失败而未执行内部断言。50 增益/混音：实际0/50/100/500/2000/5000%、正负饱和、静音、监听和录音路由独立；低幅度正负100在5000%下输出正负5000，验证只增益一次；拒绝5001且不污染旧输出。高增益逐样本处理，不增加缓冲。51 录制门控：暂停不写轨、继续监听、未录静音、回录覆盖与倍率映射。52 既有PCM采样率/声道转换：校验累计帧余数和非法输入不改输出。
详细说明：39/11的离线恒定信号样本延长为1秒，覆盖时间伸缩分析窗，幅度取整允许2个S16量化单位，仍限制时长、声道比例及前半段稳定增益。旧100ms直流样本在极慢速下不足一个分析窗，不适合作为流式音乐稳态增益判据；频率、反相声道、分块一致性和供给阈值未放宽。53用真实采集计数判定暂停未录，不能把完整歌曲补零后的输出帧数误认为已录PCM。GUI加载前置等待自动播放真正生效后再暂停，避免加载中Paused快照后迟到Play造成测试竞争。
53 原生真实设备GUI（90秒）：默认麦克风关闭，打开面板不启动；解除静音后不点录制也接收PCM并持续输出，逐设备切换、监听和静音开关、暂停监听不录、恢复录制、停止后监听、UI阻塞120ms期间持续输出。按冻结观测区间校验吞吐，避免后续累计值掩盖断流。有至少3输入时验证三路独立端点同时采集、独立静音、暂停不录/恢复写入和收尾；放弃录音后移除运行中的中间一路，等待该设备回收，另两路必须持续运行且第三路稳定ID仍为2。录制增益为0，只写零采样，不导出用户声音；显示500%、实际5000%的诊断关闭监听且不录制。无设备须失败；不足3路不计三路覆盖。两个Realtek端点可能共用互斥资源，本机第三路选择独立USB PnP输入。实际周期与包年龄不是声学往返延迟，不能据此证明拔插恢复或零延迟。
详细说明（53设备切换）：Windows逐设备切换使用SendInput点击名称和菜单条目，检查菜单真实命中及关闭、选中设备索引、该设备实际收到PCM并继续输出；不能只直接发送Qt事件或改内部设备索引来模拟切换成功。设备增益仍为0，不增加声学反馈或用户录音导出。
54 原生边界（Core，30秒）：创建不启动，实际0/5000增益合法、-1/5001拒绝；保留1020/1025历史回归，新增0/100/1000/1023/1024/2000/2047/2048/4095/4096/5000与四种静音/监听组合的控制字验证，增益不得与旗标混叠。空句柄/统计地址拒绝、未启动读不到伪造PCM、重复停止和空销毁安全。三轨合成PCM验证20000+20000-10000=30000，避免逐路过早饱和；覆盖一路仍保留其他轨，非法slot拒绝，完整尾段补零。真实枚举和切换由53负责。
55 FFT封装与频谱（Core，30秒）：先调用KissFFTCpp公开API，检查未初始化、非法/溢出长度、正逆方向、空指针/错误长度、失败保留旧计划和输出、重建计划；独立16点单位脉冲应得到全部实部1/虚部0，逆变换除以16后还原脉冲。再构造左右声道不同的解析正弦/余弦；MDX四平面顺序为左实部、左虚部、右实部、右虚部。5120点periodic Hann频点理论幅度分别512和256，独立计算中心窗口对应相位并比较带符号实虚部；直接频谱重建内部最大误差小于2e-6，零谱全静音，非法尺寸拒绝。共15条检查；不是从实现结果反推预期，也不把旧掩码算法的单位掩码当作当前输出。
56 人声分离后端（Core，60秒）：Test生成25秒加12345帧的44.1kHz双声道非零WAV，并生成3秒加17帧的短素材。完整STFT/小模型/iSTFT直接伴奏输出必须有限、非零且帧数精确不变，进度单调到100、EOF读取有界、过期源拒绝安装。模型窗口261120帧、重叠130560帧，单个ORT Session顺序处理，重叠融合后不能有未覆盖帧；运行中取消不得返回半成品，取消后仍可继续处理短素材。损坏模型、缺失模型必须有诊断且无结果对象；窗口不匹配模型、旧8/4秒配置值、重叠越界须拒绝。短素材可检出时间戳向下取整导致少一帧的问题，不放宽帧数要求。Windows核对系统CRT；需LUMAPLAYER_ORT_RUNTIME与LUMAPLAYER_VOCAL_MODEL，缺依赖即失败。数值检查不证明真实歌声泄漏量或音乐自然度。
57 四种成品（Core，60秒）：Test生成8秒、160x90、25fps、上下不对称颜色及PCM的AVI；仅在原媒体1..3秒以2倍录得1秒人声。按需求独立预期成品4秒，人声在0.5..1.5秒，其余静音；混音在前后空白段均有伴奏。分别导出两种音轨的MP3/MP4并实际解码，检查音频时长（编码填充容差100ms）、视频时长（40ms）、前缀及3..3.5秒尾段能量、视频有无、方向和尾部颜色。旧版只导出2秒必须失败，不能以文件存在或扩展名判断通过。
58 K歌UI和保存（GUI，120秒）：Test自产素材，真实点击“生成伴奏”，确认DialogManager进度控件存在、暂停状态不改变、完成后默认选择伴奏；依次切回原唱、再切伴奏，确认缓存保留且不重复推理。验证保存框的音轨/格式返回值。通过后台Job保存真实MP3，再预取消同目标任务，要求已有文件逐字节不变、临时目录无残留。保存progress/save-options/panel截图供检查。路径选择为原生系统框，不自动点击用户文件。
59 录制EOF与倍速锁（Core，30秒）：Test自产8秒视频，设置真实A/B及5倍速。Core录制命令完成后，暂停状态请求改到2倍须失败且实际倍率仍为5倍；录制播放越过B到EOF并Ended，不删除A/B。关闭录制后改速成功，恢复5倍再播放应恢复AB循环。检查完成回执及实际状态，不以入队成功替代。

运行方式：
--mode case --case <编号> --output <独立报告目录>
46至52沿用legacy入口，直接命令运行需提供Test生成的--fixture；53/58自动生成GUI素材，54至57/59自行构造必要输入。
模型环境变量LUMAPLAYER_ORT_RUNTIME指向匹配平台的ORT 1.24+，LUMAPLAYER_VOCAL_MODEL指向UVR-MDX-NET-Inst_HQ_5.onnx；旧RoFormer报告仅作历史。记录真实EXE/DLL/模型哈希、用例ID和失败，不能混用不同构建。55不需要运行模型，56/58/65必须真正加载本轮小模型。
Windows加载顺序回归：Test与App均在Qt启动前调用prepareKaraokeRuntime。可设置LUMAPLAYER_TEST_SHELL_RUNTIME为绝对路径的旧MSVCP140.dll，以模拟原生文件框扩展带入私有运行库；仅测试进程读取此变量，加载失败直接退出3，日志记录路径。随后运行56和58，必须仍选系统CRT并真正完成分离，不能仅以DLL存在判通过。未设置时只验证普通启动，不计旧库冲突覆盖。本机复现用C:/Program Files/TortoiseGit/bin/msvcp140.dll（14.34.31938.0），系统为14.42.34438.0；换环境应提供相应旧库样本，不假定安装TortoiseGit。

上一轮证据目录（旧构建历史，不作为r2新包证据）：src/temp/LumaPlayerKaraokeComplete/reports/<ID>-final。最终Release x64构建后执行22、30、31、39、40、41、46至59共20项，退出码均为0，checks.json合计216条PASS、0条FAIL（部分条目汇总内部断言，不称216个独立用例）。包括真实设备53、实际模型56、四种成品解码57、GUI及原子保存58、录制EOF及AB恢复59。组装后的试运行EXE/Core与构建哈希一致，实际启动加载自产视频并正常关闭，退出码0。未跑全量、Debug、长时压力或其他平台。
失败保留：58-ui-1暴露分离后面板被收起；58-ui-2/3暴露QTemporaryFile保留原生句柄导致系统编码器共享冲突，随后改为独占临时目录和QSaveFile提交；57-export-2暴露MP3输出媒体类型不完整，按官方MP3格式补齐后通过。早期57-export-1调用旧测试EXE返回未知用例，不属于有效验证。
历史Qt低延迟批次仅作对照：53-final-40曾30 PASS/0 FAIL，42ms为Qt软件队列采样值，不是新原生后端或声学端到端延迟；20ms断流失败未采用，早期观测区间错误的“通过”作废。
剩余验证：真实音乐主观消除质量、声学延迟、实际权限拒绝/拔插/默认输出切换、麦克风回调跨Seek的逐样本对齐、长时硬件录音与磁盘故障注入、完整EOF/关闭媒体保存人工交互、动态分辨率源、Linux/macOS及Debug。60覆盖合成磁盘压力，62覆盖Core变更标识，63覆盖最小窗口，但不能把它们扩大为全部硬件时序与资源故障均验证。后续新增用例须分配新ID。
60 磁盘录音（压力，120秒）：程序生成恒定PCM，快速模拟3000秒48kHz单声道录音（288MB磁盘，单块96KB），超过旧256MiB门槛；核对完整帧数、头尾样本、局部覆盖与旧快照独立，清理原对象后快照仍可读；不实际录制麦克风，不宣称50分钟实机耐久。
61 导出边界（瞬时，120秒）：自产161x91奇数尺寸AVI，导出到162x92偶数编码尺寸；解码核对尺寸、上下方向、静音/混音前缀及完整时长。覆盖两种MP4音轨；取消保护由58检查，不把该项算入61。中途动态分辨率素材未覆盖。
62 录制定位标识（瞬时，30秒）：经Core真实播放/暂停/调速和50ms Seek，检查每次不连续操作增加录制标识、录制时钟非负。该项证明Core标识变化，不冒充麦克风回调跨Seek的逐样本对齐测试。
63 小窗口K歌面板（瞬时，30秒）：最小视频窗口打开360x430的DialogManager工具窗，可向上/左超出视频窗口；右边缘与音量框一致且不超过播放器右侧，全部控件可见、无滚动条；放大/移动后几何同步。添加麦2/麦3、高亮控制目标；按键显示步长10对应实际100，最高显示500对应实际5000，拖动顶部显示100对应实际1000，底端及继续向下均为0，不改变其他麦或播放器音量。测试直接观察Task接收到的实际增益，预期不从Config反推。未保存录音禁止移除；删除中间槽后原第三路ID保持2、选择保持该路，再添加只能复用释放后的ID1且默认关闭，麦1无移除入口。Esc重开保留状态。Windows用SendInput覆盖已选中/非选中槽位及未固定工具条播放中的设备菜单，必须真实命中、选择并关闭；标题只改控制目标。至少2输入时执行跨槽切换且设备关闭，不足时不记该覆盖；截图检查新增叉号和文字不重叠。桌面鼠标不可用不得用Qt合成事件替代后声称通过。
多麦导出补充：57/61经公开Core C ABI写入额外两路合成正弦，先逐样本核对三路相加结果，再导出既有MP3/MP4组合并真实解码检查完整长度、未录区间、背景音与视频；第四路参数必须被拒绝。58继续验证生成后原唱/伴奏缓存切换及保存取消保护，连体外圆角视觉由实际工具窗截图核对。
延迟诊断范围：Core记录WASAPI捕获包首帧QPC年龄、输出padding、录音队列及增益，音频回调不打印日志。录音队列不在监听路径上，不能把它加到监听延迟，也不能把回调周期或一次padding采样当作声学往返时延。三路跨Seek逐样本对齐、驱动资源冲突恢复、实际拔插及声学监听仍需专项验证。
64 通用编码器（瞬时，30秒）：空路径、未打开即finish必须明确报错；通过统一FFmpegCppMediaWriter生成并重新解码MP3/MP4检查时长。Windows当前FFmpeg缺编码器时选择同库内MF适配，必须实际导出，不再只验证缺编码器错误。其他平台缺编码器分支仅验证明确失败，不计成品编码通过；57/61继续覆盖整曲、混音和视频方向。
本轮遗留修正验证：Windows Release，22、30、31、39、40、41、46至64共25项全部退出0，checks.json合计251条PASS、0条FAIL；含60有界合成磁盘压力，其他24项瞬时；报告为src/temp/LumaPlayerKaraokeComplete/reports/<ID>-r2-delivery，与旧-final分开。真实设备53不保存麦克风声音，56/58使用本地模型处理自产素材。64仅覆盖当前缺编码器的错误路径，不算跨平台编码验证；最终EXE/Core/FFmpegCpp与构建哈希一致，沿原试运行入口启动、加载自产视频并正常退出0；身份见工作笔记。
2026-10-07修正轮：src/temp/LumaPlayerKaraokeRepair/reports/<ID>-delivery，Windows x64 Release相关瞬时23项（22、30、31、39、40、41、46至59、61、62、63），均退出0；checks.json共251条PASS、0条FAIL，内部legacy断言另见同目录文本。没有运行60长素材压力、全量、Debug或其他平台。58-real-final对用户指定283.966667秒视频实际分离并安装伴奏用时59063ms，保存与取消保护通过；不证明所有歌曲的消除质量。真实设备53在授权访问设备后执行，RAW属性设置成功、驱动最小周期10ms、实际双工缓冲各1056帧；物理端到端延迟未测，不称零延迟。
失败记录：初次受限设备启动失败，旧版同样失败，授权设备访问后通过；39首次缺fixture、49首次混合路径导致报告写入失败，均纠正执行入口后重跑。58-real初次遇到加载完成前置竞争，未执行分离，不算通过；修正前置等待后58-real-final通过。外部鼠标自动化未可靠打开独立EXE面板，只验证了启动/解码/关闭，不算分离证据；分离证据来自测试工程运行真实App控件和Core。桌面旧MP3只读分析时长110.328秒、峰值12526、无S16削波，不代表已判定其全部听感问题根因。
2026-10-07 ORT加载追加回归：App/Test Release x64增量构建0警告0错误，CRT加载顺序对照为干净成功、旧14.34先加载失败1114、系统14.42先加载成功。Repair/历史批次22-crt-shell（原始报告已清理）、32-crt-shell、56-crt-shell、58-crt-shell及58-crt-shell-real共4个ID、5次执行，62条PASS/0条FAIL；均设置旧CRT样本且使用trial-ort内ORT。最后一项使用此前指定桌面283.966667秒视频，实际分离/安装伴奏63614ms。新独立EXE从原试运行入口启动，模块核对系统CRT，加载自产视频并正常退出；不把它算作独立EXE鼠标分离验证。用户反馈其他已好，录音尚未人工测试；当前停在试运行，不做发布。
2026-10-07高增益及轨道选择回归：Release Core/App/Test构建通过；54与58各执行一次，23条PASS/0条FAIL。54验证增益1020/1025/2000不会与静音位重叠；58用自产素材实际生成伴奏后依次选择原唱、伴奏，缓存复用且暂停状态不变，并通过保存取消保护。原试运行入口启动新EXE、核对系统CRT、关闭退出码0。最终报告位于src/temp/LumaPlayerKaraokeRepair/历史批次54-gain-track-switch-final（原始报告已清理）和58-gain-track-switch-final；该轮非全量、非压力，人工声学试听仍待用户完成。
2026-10-07多麦完整浮窗轮：15项相关瞬时22、30、31、32、39、49、50、53、54、57、58、59、61、62、63，Repair/reports/<ID>-multi-delivery合计242条PASS、0条FAIL；Test后续仅更新登记标题和连体几何/截图，58与63-multi-visual-final补充31条PASS。合计17次执行273条PASS，无全量、压力、Debug或跨平台测试。53在独立HECATE、USB PnP和Realtek阵列三路上验证同时采集与暂停/恢复录音、独立静音、收尾等待全部写入；57/61验证公开API混合三路PCM并实际解码整首MP3/MP4。沙箱鼠标不移动、Realtek共享资源冲突及旧API前缀采样起点错误的开发失败报告均保留；不作为最终通过证据。原入口实际启动trial-multi并核对系统CRT、正常关闭退出0；声学延迟仍待试听，不能用USB包年龄约11ms替代实际往返测量。
2026-10-07面板右侧及设备选择修正：最终Release x64用例53/63/32共3项，Repair/reports/<ID>-popup-delivery共108条PASS、0条FAIL。真实系统鼠标覆盖输入设备切换及未选中槽位直接打开菜单，验证后续PCM；最小/普通窗口、移动及未固定工具条播放场景均验证实际面板右对齐。旧版63-switch-before已检出首次点击设备名称只高亮不弹菜单；63-popup-final测试误点被面板覆盖的标题按钮后中断，补齐关闭面板前置并重跑，开发失败记录保留不计通过。原试运行启动脚本、实际新版EXE与系统CRT及正常退出通过；未改Core或音频缓冲，不代表新增声学延迟测量，不发布正式程序。
收尾清理：本轮整个工作流目录、common/LumaPlayerTest/reports/及本轮其他目录内的报告、日志、自产素材、截图、dump和临时成品均删除，不转移归档。本文及正式需求/开发文档、可复用测试源码、已发布程序/符号及tools分发材料保留，include/lib不在清理范围。历史路径仅标批次，不再是可读取的证据；需要再次验证时按现有源码、正式入口及本轮有效授权创建新批次。
当前增益映射/麦克风移除/重叠配置试运行验证（2026-10-07）：最终Windows x64 Release，Repair/reports/<ID>-gain-overlap-final中22、32、50、53、54、55、56、57、58、59、63共11项、219条PASS、0条FAIL。第一次-gain-overlap-delivery的56在3秒加17帧素材上实际少1帧，两条FAIL；定位为解码时间戳向下取整，修正后精确帧数通过，旧报告保留不计最终通过。50%串行9355ms、流水线8236ms，逐样本最大差0；0/25/75重叠、25/50短输入及中途取消均通过，交付50%。53真实三路零增益采集/录制与后台移除通过，5000%诊断关闭监听；没有声学往返测量，不能用10ms驱动周期宣称端到端10ms。原启动入口指向trial-gain-overlap并核对实际App/Core和系统CRT、正常关闭退出0。构建有既有警告，不称零警告；无全量、压力、Debug、跨平台或主观歌曲音质验收。产物身份见产品开发文档与工作笔记，临时包及报告结束工作流时清理。
2026-10-18登录连接失败与手动恢复回归（当前）
新增可复用模式：--mode account-recovery --account-gateway-pid <独占客户端网关PID> --output <新目录>，仍在LumaAccountGuiProbe中实现，不新增媒体稳定ID或Account测试工程。独占外层最初只启动网关/AccountServer，故意不启动LumaPlayerServer；探针揭示标题并打开真实登录框，等底层真实30秒预算结束，独立要求仍为非法/VIP0、networkResult=NI_TIMEOUT、状态文字不再等待且重连按钮可用，保存connection-failed.png及reconnect.ready。外层看到标记后启动LumaPlayerServer，等真实ready后写service.ready；探针点击原刷新位置重连，再执行原注册/退出/重登/错答/正确答180秒VIP/同订单幂等闭环。不能提前开业务服务或只改UI字段冒充重连。
本次结果：src/temp/LumaPlayerVip-20261016/gateway-fix-20261018/run-162614-11d152为缺服务→真实超时→服务启动→同一任务手动重连→账户闭环，pass=true、connectionRecovery=true、stage11，已查看失败页截图。run-162858-334c0a是发布后common实际Test/正式23个DLL的正常账户闭环，pass=true、stage11、connectionRecovery=false；两批实际SQL均为产品101/VIP1及订单180秒、幂等到期不变，各自六个自建进程正常退出0。这是两个模式，不把其中重复的账户步骤计为多个独立稳定用例。
窗口与发布：最终21/30/32/43四项相关瞬时仍为6/29/13/17条PASS，共65条、0FAIL、完整序列并退出0。common实际App启动、可见及正常退出0，见app-start.json；release/release.json核验App/Test、匹配PDB、7z极限压缩及23个DLL前后原字节。新版安装包成功生成，精确身份见开发文档。没有测试全量媒体/K歌、压力、其他平台、真实支付、180秒墙钟或系统安装。
实际用户环境：只读诊断确认NCM已运行/就绪并连远端5203，但101握手返回-8并最终-9，未取得业务ready；没有执行真实账户写操作或替换网关。受控本地恢复测试通过不能写成远端服务部署已修复，维护方仍需核对线上注册/实例。
失败记录：run-162405-6ec462首次新增夹具未先揭示标题就点击，未进入账户框，等待标记超时；已修正测试前置后新批通过，不记为产品崩溃或通过。原始失败日志保留。connection_probe.cpp为本轮临时不登录握手探针，非正式构建依赖；结束时与该临时根全部清理。
最终格式收尾：仅删除LumaAccountGuiProbe.cpp末尾换行并重建Test，无逻辑变动，App原字节不变；最终Test在run-163530-c70f31完成同一真实账户/VIP闭环，pass=true、stage11、六个自建进程退出0，再增量发布其EXE及最终匹配符号。恢复场景与65条窗口检查仍引用相同逻辑的前述证据，不冒称此次再次执行；release-final/release.json为最终身份，Test实际哈希及符号包见开发文档。既有C4251仍保留；Test不进入安装包，安装包仍对应同一App。

2026-10-18登录与独立VIP充值初次发布回归（历史；当前修正见上节）
对象：本轮新编App/Test，Windows x64 Release、VS2013/Qt5.5.1，与当前common保留的23个DLL组合；不重编Account、NetSender、Core或网关，不把旧试运行的通过套给新组合。本次源码沿用此前已实现的独立登录/充值功能，没有新增媒体逻辑；测试范围为一个账户闭环和既有21/30/32/43四项窗口瞬时，不是全量67项或压力测试。
账户实际步骤及独立预期：启动初始非法；标题登录→真实DialogManager注册→标签VIP0→退出非法→密码登录VIP0→标题充值→固定非支付二维码→服务端题目。先错答，仍VIP0且无到期；再正确答，标签VIP1、到期在提交/回复UTC加180秒区间、订单已履约。再经原Task提交同订单，VIP到期完全不变。每批使用新MySQL数据目录和随机新库，实际AccountServer/LumaPlayerServer为当前common正式程序，网关为仓库已有独占诊断宿主，未替换他人的正式网关。
账户结果：src/temp/LumaPlayerVip-20261016/release-20261018/run-020848-74c58c为发布前私有输出，run-021050-a7b782为发布后的common/LumaPlayer/LumaPlayerTest1.0.exe和实际正式DLL；均pass=true、stage11，数据库记录为产品101/VIP1及duration=180、fulfilled_until-confirmed_utc=180，各自六个自建进程正常退出0。两批是同一场景复验，不重复计为新稳定ID。保存实际title-entries-minimum.png、account-vip0.png、recharge-vip1.png；二维码不具收款能力。
窗口结果：release-20261018/window-21为6条PASS，30为29条、32为13条、43为17条，合计65条PASS、0FAIL，均有GUI sequence complete且退出0。覆盖最小标题双入口不重叠、图钉、全屏/最大化/Esc、关于框/模态/阴影/关闭、初始半屏尺寸与窗口恢复；采用与发布逐字节一致的Test。另直接启动common实际App，窗口出现且正常退出0，见app-start.json；不把它当整套App鼠标体验验收。
构建及交付：日志在release-20261018/logs，App/Test均退出0，存在既有FFmpegCppMediaWriter.h C4251警告。release/release.json记录增量仅两个EXE，23个DLL的前后SHA256完全不变；PE与PDB GUID/Age、7z -mx=9完整性和解压字节通过，未变DLL旧符号保留。安装包通过common/setup.sh及既有ISIDE /cc重新生成，实际哈希及大小见开发文档，未执行安装。
失败/限制：run-020732-3650e2的临时MySQL初始化退出0xC0000142，未进入账户验证；改为隐藏窗口启动后完整重跑通过，系统根因未知，不记为已修复产品bug。ISCC首轮报告自身ISCmplr.dll校验不匹配，后用仓库既有ISIDE入口生成成功，失败日志保留。未做第二产品真实授权往返、媒体/K歌全量、Debug、压力、其他平台、180秒墙钟到期长测、真人体验或安装执行；SQL仅本产品写入和已有Account隔离源码核对不能代替未做的跨产品动态测试。
复用入口：正式测试EXE --mode account --account-gateway-pid <本地独占就绪网关PID> --output <新目录>；前置为独占AccountServer/业务服务和测试库，不使用默认公网或正式账户数据。窗口例为--mode case --case <21|30|32|43> --output <新目录>，素材由Test生成。verify_release.py/verify_windows.py只是本轮临时夹具，不作为正式编译依赖；结束工作流时清理本轮原始报告和测试库，正式测试源码与本文保留。

2026-10-16登录与独立VIP充值回归（历史试运行，已由2026-10-18发布更新）
复用src/LumaPlayerTest/LumaPlayerTest/LumaAccountGuiProbe及既有--mode account --output <独占目录>，不复制Account算法或扩成新的媒体全量批次。真实账户测试仅在外层夹具拥有的本地网关、AccountServer及独立MySQL测试库执行，禁止误连175.24.198.162默认公网。源码/构建/测试状态分别记录，不沿用历史通过。
步骤与独立预期：脏内存构造仍初始非法且所有新标量有确定值；真实标题登录打开DialogManager，注册后VIP0、退出变非法、密码登录恢复VIP0。关闭账号框后真实标题充值打开另一内容类型，演示二维码为非支付内容并完整可见；获取题目读取服务端原文，测试只独立计算一道算术题。先错答，必须为WRONG_ANSWER且仍VIP0；再正确答，等待服务端成功、实际标签VIP1和对应到期值处于提交到回复UTC之间加180秒的区间。再经原Task入口重复提交同一题/订单，履约到期值必须完全不变，不能只验证网络提交成功；最终正常关闭收尾。
边界：服务未开放数学题时不发题/答题；未登录充值先走登录，不显示旧账号题目；断线和退出清除题目及资格，VIP按Account的AUTHENTICATED和产品101结果显示。服务端可信产品覆盖与(user_id,product)隔离做源码核对；本轮若未执行第二产品真实授权往返就不得称跨产品动态测试通过。
预算：本机Windows x64 Release，探针总预算90秒，输出account-gui.json、真实窗口截图及原日志到本轮src/temp/LumaPlayerVip-20261016。不做题型穷举、全量媒体、压力、180秒墙钟到期长测或其他平台。失败、缺条件和取消如实记，不能以空题目、窗口出现或退出0代替整个状态机通过。
实际结果：最终run-224613-9a9995/result.json为pass=true，真实Qt/AccountServer探针到stage11；注册VIP0、退出重登、错答不发VIP、正确答VIP1和同订单重试到期不变全部通过。隔离数据库只出现产品101的VIP1记录，订单duration和履约差值均为180；这是本产品写入证据，不替代第二产品真实授权往返。此前run-224252-915d42为同一场景独立通过批次，不重复统计为新用例。最终gui、NCM诊断宿主、LumaPlayerServer、AccountServer、NSM诊断宿主、MySQL六个自建进程均退出0，其他会话正式网关未停止或替换。
界面证据：同批gui/title-entries-minimum.png验证最小430像素宽标题的双入口及原窗口按钮不重叠；account-vip0.png及recharge-vip1.png保存实际DialogManager窗口、可见VIP等级、非支付二维码和答题结果。矩阵固定内容为LumaPlayer DEMO - NO PAYMENT；二维码不是付费订单或收款证明。
既有窗口回归：最终Test在windows-final-21、windows-final-30、windows-final-32、windows-final-43各执行一个瞬时批次，共4个既有ID、65条PASS、0条FAIL，均正常退出0；覆盖空窗口/图钉、最大化/全屏/Esc、关于模态/阴影/关闭、初始半屏限制/窗口恢复。账户场景仍复用--mode account，不扩媒体稳定ID，不将这四项称全量67项或K歌验证。
失败及无效尝试：首轮外层夹具连接正式单例规则时网关返回REUSED，未进入账户闭环，已停止自身MySQL，不能算通过；改用仓库已有独占诊断网关宿主后才执行上述有效批次。一次PowerShell直接启动GUI未可靠取得退出码，已用拥有进程句柄并等待结束的方式重新执行四项。开发期修复纯C接口不暴露C++成功枚举、隔离SDK缺CorrespondParam导入库及测试缺命令声明的问题；最终App/Test构建退出0。依赖头仍有既有FFmpegCppMediaWriter.h C4251警告，不称整个依赖链零警告。
2026 年 10 月验证记录。复用方式：LumaPlayerTest1.0.exe --mode account --account-gateway-pid <独占就绪网关PID> --output <独占目录>，后端需已有本地AccountServer、LumaPlayerServer、网关及独立测试库；未指定PID时沿用自动发现，测试前必须确认不会误连公网或正式账户。外层verify_isolated.py仅为本轮临时夹具，不是正式工程或后续构建依赖；需要复现时按当前接口重新准备隔离环境。报告和截图为本轮临时证据，结束工作流时删除，正式测试源码和本文保留。

2026-10-15账户与v3网络基础版
实际Windows x64 v120/Qt5.5.1构建App/Test及两个C ABI桥接DLL通过；T11-common-luma使用精确common程序/DLL，真实标题鼠标点击→DialogManager→注册→实际标签普通VIP0与截图→退出→密码登录通过，gui/account-gui.json的pass=true/stage5。服务101、内部AccountServer、NCM/NSM均为真实独立进程；生产Wasm亦通过注册/查询/退出/密码登录。
PE导入、模块RSDS/PDB GUID/Age与符号7z解压原字节由T10-common-release核验。原Core/FFmpeg等未变模块未重新发布。common/setup.sh实际成功构建新安装包84357461字节，未执行系统安装。NetWorkTest基础14/14、Account服务基础7/7、官方微信v3登录及VIP0可见同源链路通过，详见NetWorkTest测试文档。
本轮没有重跑本文件所有历史媒体/卡拉OK用例，没有默认完整压力、Mac/Linux/Android/iOS目标编译或手机实机。NET_SENDER_IN_PROCESS的同进程分支另在Windows宿主实际编译/链接/生命周期检查PASS且未链接ProcessWork，此结果不能称手机工具链通过。
新App/Test、两桥接DLL与随包NCM的符号在symbols-LumaPlayer-20261015-gateway-v3.7z，未变DLL原符号关联保留；当期发布身份由下文记录，不沿用历史App哈希。

发布记录（2026-10-15 Windows x64 Release）
LumaPlayer1.0.exe SHA256 51F5E89E18E165044B09A82B3E4FA8440AC533B2A44AEEF134512511DF9076B8
LumaPlayerTest1.0.exe SHA256 5A2BDA0338229B055BD18E67E130E077AAEFB32B9831CB59133933BECB6B60AF
Account.dll SHA256 264D4C965B081017DD9611E3A4428EF7014E3001AEB29DA694885EAC9AA301C5
NetSender.dll SHA256 46048D61C2B1C9F04EC0E42AE902E4921ED0060B338E8D7170FC574E498FB8CB
NetClientManager1.1.exe SHA256 CC02D1AD4E91AE0D19B6A1E0ECC93A5D1C572877058D557B7772DCC41C8D758C
匹配符号：common\LumaPlayer\symbols-LumaPlayer-20261015-gateway-v3.7z
发布核验：PE导入、RSDS/PDB GUID/Age、7z完整性/解压字节与客户端无网关签名私钥均通过；原厂libmysql缺PDB不冒充符号完整。
安装包SHA256 EA84A826E10A7968E60DAA5F8AC054A3C7405F1839DF6694C3D3DC785E0E34DF

2026-10-16 最终发布验收（本节优先于此前历史未测状态）
T36精确发布回归：21套全部通过，含74项原生、3节点8客户端100轮压力、慢通道隔离、断线重连、30秒总恢复预算、真实IPC及上传下载；未测试跨物理服务器和长期耐久。
common-r2-gui：官方微信真实Wasm/TCPSocket/原生视频，共12项通过，错误数组为空；非法→真实登录→普通VIP0可见，男女声真实生成并进入8任务排程。冷定位2637/3981/4416ms，缓存定位1025ms，跨分片最长观测无进度1186ms；未承诺无缝或手机真机性能。
common-r2-cook-mesh：跨认证节点Cook/Account、媒体、入口故障恢复及手机会话替换通过。common-r2-luma：精确common的Qt标题/DialogManager注册VIP0、退出及登录通过。
另有Wasm ASAN/UBSAN46/46、CookWx自检210/210、AccountServerTest真实MySQL11/11通过，证据见NetWorkTest测试文档。
本次目标Windows Server2012 R2 x64：静态Unicode男声宿主和旧计时退路已验证；没有目标系统实机，实际运行证据来自开发机及强制旧分支。Ubuntu未交付完整构建/语音适配，Windows包不能直接搬过去。
该历史发布曾逐项核对程序/PDB及语音哈希；当前身份见common/NetWorkTest/测试文档.txt第七节及voice-runtime内正式manifest。仅保留当前产品符号包，14个旧包已随流程结束删除。未改用户INI/身份/媒体/正式数据库；13个本轮独占测试库已按INI精确名单清理，6个正式账号/VIP及Cook快照前后校验相同。
本工程发布字节：
LumaPlayer1.0.exe SHA256 9E63679F9B359280B06B423E796C32B425981C3537212D16A3CAE456E777E35B
LumaPlayerTest1.0.exe SHA256 30F57AE4AED08371615F060B8C401D1E94F9BF45A041B8F2A6FE89E40C7E572B
Account.dll SHA256 367BB9DF116A95DA54AA791C0A4D05E02DC97FDC8A2699D460218F8B4BE19E91
NetSender.dll SHA256 B8B9B681938B983E62EDC75BC913C3E147168C592A44D73EE4DF9EED91B603D4
NetClientManager1.1.exe SHA256 5BD19F7C50D2F661E96DB18E4CEA2E6928A7FC25D777A03952C3BD5ED02C9FC5

2026-10-16 T37最终修复、复测与发布
本批修复6类已复现缺陷：服务满容量交接误退出；就绪回调断线误完成连接/取消恢复期限；文件最终flush/close期间取消仍发布；内部服务缺失时失败OPEN清理误断整个业务服务；排队RPC取消后仍执行；慢业务请求回调阻塞其他根并导致全服务退出。
容量交接同时补齐两处本地/网络Link推进：消费控制帧后继续progress解出合并TLS中的下一个控制帧，控制背压或预算耗尽时不能先分发后续业务密文。service_capacity每次连续5轮，2组独立复现回归及最终整批/精确发布回归均通过，容量8始终保留7个健康客户端。
失败及修正记录：capacity-before、wx-callback-before.log、file-before.log、cancel-before（依赖缺失）、cancel-before-2（取消仍执行）、slow-callback-before的失败事实在此保留，原始文件已清理；第一次详细回归虽通过，精确发布复测及detailed-final发现控制帧未完全推进的遗漏，修正后重新执行完整detailed-ordered，不用旧通过替代最终代码。
最终完整回归：detailed-ordered批次结果（原始报告已清理），24/24套PASS，74项原生PASS，Wasm文件宿主14/14PASS；真实IPC/TCP、父子调用、事件、窗口/取消、30秒恢复、慢通道和集群均通过。
集群：3节点、8客户端、100轮、800次尝试，798成功、2次主动故障注入中断，138353203字节，三个实例均实际服务。不是长期耐久或跨物理机器结果。
精确发布复测：common-final-regression批次结果（原始报告已清理）四套PASS，覆盖回调重入、5轮容量交接、慢业务/取消/内部依赖后启动、文件取消。
产品：common-final-gui批次结果（原始报告已清理）官方微信12项PASS、errors=[]，真实Wasm/TCPSocket、登录VIP0、视频三次冷定位/缓存定位/连续跨片、真实男女声及排程；common-cook-mesh批次结果（原始报告已清理）跨节点Cook/Account、媒体、入口故障和手机替换PASS；common-luma批次结果（原始报告已清理）真实Qt标题/DialogManager注册VIP0、退出和登录PASS。
语音环境：第一次受限执行的SAPI返回0x80045040；独立同样调用确认正常本机权限可合成，最终GUI在正常权限下完整通过。没有为通过测试更换女声实现或跳过男女声检查。
发布：T37为历史15模块发布；当前模块及符号身份见common/NetWorkTest/测试文档.txt第七节，符号tag=20261016-gateway-bugs-t37r2。最终程序与完整回归所用SDK二进制逐字节一致。第一次发布不是最终版本，其过程副本已清理。Luma安装包已重新生成；14个旧符号包曾移出运行目录，现随流程结束删除；当前程序及匹配符号保留。
保护：正式6个账号、VIP、迁移行和Cook快照前后哈希一致；仅按本轮Luma生成INI删除1个随机测试库，该次清理已核对完成，原始清单随工作流删除。既有mysql.data/SQLite/WAL备份、INI、identity、nodes.cache、媒体不作为冗余删除。
边界：HTTP/SOCKS、多目标桌面门面、亲和、动态排空等未约定能力不扩；Mac/手机/Server2012R2没有实机，不声称跨平台实测。本轮未改Wasm二进制，只同步两份共享JS；未改ProcessWork Windows/Linux。
本产品最终发布哈希：
LumaPlayer1.0.exe SHA256=B50623285AAC673094C6D913B4A0C1B79CADC2CDA72A390DB776A9C9D595410B
LumaPlayerTest1.0.exe SHA256=A6101A0FE0ABCB97F19842C1042C70B3CBA000353F53B09930616E4BDBAB266D
Account.dll SHA256=1DF98C43F7AF5E5639CD97C605E5073A07FD05AB8BE32D9B9B5088DDC21ECAD0
NetSender.dll SHA256=2829B75991D815640FF1D8B9116CA3EEF6839FC123DF893AFCCC1D42CC1B7695
NetClientManager1.1.exe SHA256=579E1FE8FCDF522CD13C9DDF41356E8717AE03C30053AE39D0CFD9CC334870C0

2026-10-16 网络补测发现的账户初始化回归
现象：NetWorkTest真实Qt登录用例偶发在阶段0报告Client did not initialize as illegal。VS2013最小复现确认含std::string结构体仅m_state()未清零标量，预填0x5a后category=1515870810。
修复：LumaPlayerAccountState显式初始化所有标量，既有--mode account在启动时使用预填脏内存断言全部初始字段及空文本。未改Core/解码/音频、公开网关协议或账号服务。
实测：历史批次20261016-coverage中的luma-fixed及fixed/luma-account（原报告已清理），通过真实网关/独立AccountServer/隔离MySQL、Qt标题/DialogManager注册VIP0、退出和密码登录；最终批使用发布后的EXE及原有正式DLL。luma-after批因隔离MySQL到期自动关闭造成的超时保留为失败，不算通过。
发布：更新主EXE、Test EXE及匹配symbols-LumaPlayer-account-init-20261016.7z；安装包通过既有ISIDE /cc重建，不执行系统安装。旧符号包仍含未变DLL符号，保留。身份见NetWorkTest测试文档第七节，不扩大为全量媒体/卡拉OK或五端验收。
*/