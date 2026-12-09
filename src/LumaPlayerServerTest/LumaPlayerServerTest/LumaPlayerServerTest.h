#pragma once
// 文件末尾收录测试入口、用例预期和历次验证记录。
#include "../../LumaPlayerServer/LumaPlayerServer/LumaPlayerServer.h"
#include <map>
#include <utility>

/** 真实桌面网关RPC探针，单线程驱动并独占本测试进程的NetSender生命周期
*/
class LumaGatewayRpcProbe : private NetSessionListener
{
public:
    /** 初始化未连接的测试状态
    */
    LumaGatewayRpcProbe();

    /** 经指定客户端网关验证产品隔离、两个业务失败和一个取消，业务阶段最多等待十秒
    @param [in] gatewayPid 本批持有的NetClientManager正数PID
    @return 全部终态匹配且连接保持可用时为true
    */
    bool run(int32_t gatewayPid);

private:
    /** 记录真实就绪代次和协商结果
    @param [in] generation 本轮非零代次
    @param [in] requests 在途请求上限
    @param [in] chunk 协商块字节数
    */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 依据预设结果核对每个请求唯一终态
    @param [in] generation 请求所属代次
    @param [in] id 原请求号
    @param [in] product 产品号，必须为101
    @param [in] type 原命令号
    @param [in] status 传输结果，失败和取消分别核对
    @param [in] data 借用回复体，本用例不读取
    @param [in] size 回复字节数，预期为零
    */
    virtual void onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* data, uint32_t size);

    /** 拒绝本用例未发起的事件或文件帧
    @param [in] generation 当前连接代次
    @param [in] frame 借用帧，不保留其字节
    @return true消费，并将用例记录为失败
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 正常清理外的断线均记录失败
    @param [in] generation 结束的代次
    @param [in] reason 关闭原因
    @param [in] detail 诊断码
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);

private:
    // TLS和应用握手已就绪
    bool m_ready;
    // 出现不匹配结果或非预期断线
    bool m_failed;
    // 正在执行本测试主动清理
    bool m_stopping;
    // 当前非零连接代次
    uint64_t m_generation;
    // 已收到的唯一终态数量
    uint32_t m_results;
    // 请求号对应的命令及独立给定预期状态
    std::map<uint64_t, std::pair<uint32_t, uint32_t>> m_expected;
};

/* 【测试说明】
在 src/LumaPlayerServerTest 运行 version_release.sh，使用 VS2013 Release x64 编译测试工程。运行 lib/LumaPlayerServerTest1.1.exe 检查账户路由，真实网关测试的参数见第四节。
用例、预期和实测在本头文件维护。带日期的发布位置、旧版本号和哈希仅用于识别对应历史批次。

LumaPlayerServer测试文档
2026-12-08 小内存启动专项（Windows x64 Release）。无参数运行测试程序核对 22 项账号路由。启动独立回环 NetServerManager，分别以默认参数、--low-memory 启动 LumaPlayerServer 并指定该网关 PID。预期两次均出现产品 101 的 LUMA_SERVICE_READY，停止时返回 0。大内存开发机上实测默认 64 块，显式小内存 16 块，两个配置单条正文上限都是 16440 字节。
自动选择与拒绝边界用独立测试程序替换内存查询值，其余沿用真实 IPC 和网关。物理 2 GiB、可用 224 MiB 时自动选 16 块并完成注册；物理 2 GiB 加 1 字节、可用 512 MiB 时使用 64 块；物理 2 GiB、可用 192 MiB 时拒绝接收初始化，返回 1，输出 ipc_init_receive 和内存快照，未上报就绪。这三组是内存快照模拟。目标服务器的整机占用、持续负载及账号注册需部署后验证。
2026-12-07 Windows x64 正式发布复验。Release 可执行文件通过 --help 启动检查，配套测试通过账户路由 22/22。使用同批服务源码与隔离注册凭据，在本机网关、产品服务、AccountServer 和测试数据库上完成两轮登录及 VIP 操作。
当前验证（2026-12-06）：Windows x64 Release 1.1。本地路由边界、真实客户端网关 RPC、账户服务转发、重连和多客户端请求见第四节及播放器测试文档。
待验证重点：接收器初始化失败后的回调注销；Task未接纳和Uninit暂忙；停止/重连期间迟到消息；请求额度32与在线通道256的独立限制、满额拒绝后存量连接可继续工作；Account慢响应不阻塞串行网络回调；逐操作终态延迟及反复退出后的资源收敛。NetSenderLocalInbox已使用库的无锁MPSC队列，不能再从其他线程并发消费。客户端本地录屏不新增服务RPC。
证据清理（2026-10-26）：所属“LumaPlayer新网关接入与整体回归”已按用户要求结束，登记的R1/R2/Audit独占测试/SDK/报告/临时数据库和备份均清理。下文这些批次路径仅作历史标识，不再有可读取原始证据；common/LumaPlayerServer/reports及common/LumaPlayerServerTest/reports核对不存在。正式服务/Test、可复用测试源码、三份文档及匹配符号保留；不把清理视为新一轮测试通过。
版本：1.7（网关4.29重编与正式目录复验）
更新日期：2026-10-26
当前验证（GatewayRepublish-20261026）：无业务源码变化，服务/Test以网关4.29公开x64 Release静态SDK在原VS2013工程重编。候选server-rpc通过选择9/9、两个未知请求FAILED及取消CANCELLED、服务与宿主有序退出，0.788秒；发布后common-rpc使用实际正式服务/Test再通过相同验证，0.746秒。两批均五个自建进程退出0、cleanupErrors=[]，不把重复执行相加为18个唯一用例。
当前身份及限制：服务/Test和完整两份PDB归开发文档1.6，旧Test静态代码已被本次重新链接替换。证据在src/temp/LumaPlayer/GatewayRepublish-20261026/{server-rpc,common-rpc}，SDK/对象在src/temp/LumaPlayerServerTest/GatewayRepublish-20261026；本次是工作流外普通发布，不恢复已结束流程。没有重跑真实账户数据库、负载、全网关107项、长期运行或其他OS；下面同日源码复核及账户结果为前次批次，不是本次新增通过。
本轮复核后验证（2026-10-26）：服务端三份自有C/C++文件及ServerTest两份共496行逐文件复核，未确认需修改的服务端缺陷，源码与正式EXE保持原字节。复用现有run_detailed_tests.py::run_luma_server，service-directed选择9/9、真实RPC未知请求FAILED两次及取消CANCELLED一次、有序停止全部通过，0.664秒，五个自建进程退出0且cleanupErrors=[]。同服务组合参与客户端正常/缺服务恢复及common发布后账户闭环，均stage16并有独立SQL验证。证据在src/temp/LumaPlayer/Audit-20261026，随所属工作流结束清理。未重跑上游网关/Account全量、长期负载或其他OS，不以短测证明绝对无泄漏。
符号留存核验（2026-10-26）：服务/Test原字节未变，无重新编译或业务重测。按新规则只留symbols-LumaPlayerServer-20261026-current.tar.xz，两份PDB全部与正式EXE GUID/Age匹配，xz最高级别及读回原字节通过；旧包全部删除。客户端相关Qt移除/轻量窗口验证见LumaPlayerTest.h第一节，不增加本服务功能通过数；当前完整符号身份见开发文档。
当前批次：GatewayAccount-20261024，Windows x64 Release、VS2013；复用当前StandaloneNetwork静态SDK，原Server和ServerTest工程均构建成功。无AccountServer、网关及基础库源码修改；本轮服务代理closed改为标记后在poll外收敛，接收器只按成功取得的所有权回收，发现非法/歧义不无限重试。
定向服务回归：现有run_detailed_tests.py::run_luma_server使用最终服务/Test和同源诊断双网关，选择9/9、两个未知请求FAILED及一个预留取消CANCELLED，四组全部PASS；service-release-final运行0.656秒，五个自建进程退出0、cleanupErrors为空。不把重复执行的9项选择或3个终态累加为更多唯一用例。
实际账号集成：当前产品101服务、维护方common/AccountServer程序及独占回环MySQL与真实Qt客户端完成stage16；正常及30秒缺服务失败后显式重连均通过，独立SQL确认仅产品101/VIP1、180秒订单履约一次及另一个订单取消，详情归LumaPlayerTest.h第一节。AccountServerTest现有16/17/26/102/104/105/109/111/112/119十项全部PASS，含12次客户端生命周期、取消/容量返还、服务重启和旧会话迟到响应；这是复用上游的定向集成补证，不冒称本服务含对应业务实现或全部媒体/全网关回归。
证据：src/temp/LumaPlayer/GatewayAccount-20261024内service-release-final、boundaries-final、account-format-final、recovery-format-final；最终服务构建及SDK在src/temp/LumaPlayerServerTest/GatewayAccount-20261024。临时目录结束流程时清理，正式文档和交付文件保留。未做其他OS实编、跨物理节点、真实支付、180秒墙钟到期、安装执行或长期耐久；本机PASS不代表线上服务已经部署。
当前已发布：服务SHA256=70bcabda5b1c14e90a078b529f64659f386a880148743f88954eca0d639e1306；Test=b96f0bda1cfcd201234019d8050fad3058713c9be972e6a63f72103a5dce228c。common实际组合post-publish-account再次stage16/SQL通过，8客户端30秒查询1604次显式/1612次结算、p95=167.544/p99=182.039ms，退出收尾无错误；逐接口小样本及资源曲线见客户端测试文档第一节。两份匹配PDB以tar.xz preset9+extreme发布并从正式包提取匹配实际PE；未变基础库符号不混换，详情见开发文档。
以下2026-10-19及更早“当前交付”等说法均为历史记录，不沿用历史哈希。
历史证据清理（2026-10-23）：LumaPlayer旧工作流结束时已删除src/temp/LumaServerTestCleanup-20261019；第四节记录的verified、runner及故障反例路径仅保留历史批次身份，原始报告/程序副本已不可读取。本次未执行服务端测试或更新发布身份，其他任务的SDK及报告保留。
当前交付：gateway-rebuild-20261017已用新网络静态SDK重编并发布LumaPlayerServer.exe和匹配符号。真实产品101→内部AccountServer→隔离MySQL的注册、VIP0、退出/重登、伪造改密拒绝，以及新Account/NetSender双DLL的真实Qt账户流程PASS；进程正常停止0。证据src/temp/gateway-rebuild-20261017/regression-final/luma-account，身份统一见NetWorkTest测试文档第八节。
2026-10-17批次没有重编/发布LumaPlayerServerTest或重跑其旧多正式网关夹具。2026-10-19仅重编测试程序、迁移测试编排并执行相关回归，见第四节；未更新common中的任何EXE、DLL、符号或安装包，未测真实支付、媒体业务、其他OS或长期运行。

以下为此前批次的历史记录：
2026-10-16当前交付：网络完整33组、原生75项、诊断Wasm47项、账户服务15项通过；Cook共9项含2项官方GUI，Luma实际Qt账户链路通过。用例、环境、历史阻塞及当前发布身份见common/NetWorkTest/测试文档.txt第一、六、七节。common中的reports已清理，以下历史批次不覆盖当前摘要。
2026-10-16工作流结束说明：用户要求结束全部工作流。网络初版与网关集群两条流程的成果已归位到正式源码、发布程序和需求/开发/测试文档；原始报告、日志、截图、临时工具链、隔离测试数据、构建中间文件及旧版本过程备份按规则清理。下文历史批次名和报告文件名仅标识当时验证范围，不再作为可访问文件；最后发布身份及验证摘要以common/NetWorkTest/测试文档.txt第一、六、七节为准。正式源码、可复用测试、当前程序及匹配符号、配置和语音资源保留。迁移备份曾在结束时保留；CookServer中的旧迁移源、备份及工具已按用户后续指令移除，真实数据库未删除。本次结束不新增功能或目标系统验收。
版本：1.2
更新日期：2026-10-16
本次报告归档：本进程最新批次：真实产品101服务、AccountServer和隔离MySQL完成注册/密码登录/退出/VIP0；伪造独立改密验证凭据被AccountServer拒绝，真实Luma Qt账户入口通过。此前单独ServerTest的9项选择/3个RPC终态和4组进程夹具属于另一源码复核批次；其未发布边界保留，不与本批次数混算。
本次整理只复核原报告和实际文件哈希，未重新编译或执行功能测试。发布程序、配置、资源和匹配符号保持原字节；后续测试把输出放独占临时目录，结束后归入本文再删除reports。
范围：产品101独立服务与账户基本闭环，Windows x64 Release v120。

一、实际通过
独立静态EXE构建，通过PE检查仅系统DLL；PDB GUID/Age匹配、7z极限压缩和解压原字节验证。T9-final-luma-6及T11-common-luma使用真实网关、NCM、LumaPlayerServer、独立AccountServer和生产Wasm；注册/查询普通VIP0/退出/密码登录通过。
Qt实际标题点击打开DialogManager，注册后实际标签VIP0并截图，退出后密码登录再次普通VIP0通过。T11使用common实际EXE/DLL，不只测私有构建目录，gui/account-gui.json为pass且stage5；截图account-vip0.png。网络基础14/14及AccountServerTest基础7/7另见NetWorkTest测试文档。

二、限制
本版服务承接Account相关命令，其他命令明确失败，不包含媒体点播或真实支付。没有全量压力、服务器长时运行、五端实机或全部播放器媒体回归。ProcessWork Windows/Linux实现未改，Mac条件适配未实际编译。故障恢复新TLS不重放原业务；真实提供商未配置。

三、2026-10-16产品接入源码复核
范围：只修LumaPlayerServer的自动网关选择，新增LumaPlayerServerTest正式回归；未修改Account相关实现、网关或底层库，不启动数据库。本次不发布，以下构建物不替代后面的历史common发布身份。
缺陷：旧服务用processFirstPid，在两个同名NSM存在时仍随意注册。修正版枚举并要求唯一候选；歧义立即返回NI_INVALID_ARGUMENT并要求--gateway-pid。显式正数PID不受其他候选影响，无候选仍允许等待。

1. 历史 PID 选择测试（2026 年 10 月，已由第四节入口取代）。
入口：LumaPlayerServerTest.exe，无参数运行并以退出0表示9项全部通过；实际调用LumaPlayerServiceTask::selectGatewayPid，不复制生产选择算法。
预期：无候选NOT_FOUND且输出0；唯一57选择57；57/99歧义INVALID_ARGUMENT且输出0；显式99忽略歧义；负指定PID拒绝；候选0拒绝；候选UINT32_MAX拒绝；候选INT32_MAX接受；显式57无候选仍接受。逐项打印实际返回/输出，不使用assert或故意崩溃。

2. 历史桌面通道命令（当前命令见第四节）。
入口：LumaPlayerServerTest.exe --gateway-pid=<本批NCM正数PID>；先执行选择边界，再在10秒总预算内经NetSender/ProcessWork/NCM/NSM连接真实产品101服务。
预期：两个未知业务类型12345/12346分别返回NI_RPC_FAILED且无体；第三个预留请求取消返回NI_RPC_CANCELLED；代次、产品、原号和类型准确，终态恰好3个，另外两个失败不受取消影响，连接仍就绪。该用例不发送Account业务请求。

3. 历史进程夹具的适用边界。
此前通过同机启动两个正式NSM制造自动发现歧义；现有正式网关每机唯一，该启动前提已经失效，旧脚本及调用说明已移除。纯选择歧义仍由第1项覆盖，不冒充当前运行期findGateway的进程发现回归。正式网关就绪、唯一实例及替换继续使用NetWorkTest的singleton、replacement；真实Luma服务注册、桌面RPC/取消和正常停止已迁入第四节的统一入口。

4. 本次实际结果。
VS2013/v120 Windows x64 Release的服务和ServerTest构建成功，日志无编译错误或警告；复用src/temp/NetWorkTest-20261016-coverage/sdk现有静态依赖，私有OutDir/IntDir，不重编或覆盖其他工程。
证据根：src/temp/LumaGatewayReview-20261016。smoke/result.json为pass=true，4组通过、选择9/9、RPC终态3/3；baseline.unexpectedRegistration=true，说明不是仅验证修正版能启动。所有4个本批常驻子进程退出0。
精确common/NetWorkTest原生63/64/66/75/76共5/5通过，覆盖文件确认/映射/实际异步I/O、信用、父子来源及取消；报告network-focused.csv。另复用既有slow_channel脚本：慢端唯一终态、同服务共享NODE健康用户29次回复；recovery-entry脚本：原生C ABI及桌面NetSender入口故障恢复新TLS、不重放，本机约950ms。这两个批次的实际JSON报告保存在同根目录。
本次构建物：src/temp/LumaGatewayReview-20261016/bin/LumaPlayerServer.exe及LumaPlayerServerTest.exe。未覆盖common的程序、PDB或安装包；未测试真实账户/VIP、人工界面、全量媒体/卡拉OK、长时压力、跨物理服务器或其他平台。

四、当前服务端回归入口
独立运行 LumaPlayerServerTest1.1.exe，检查 39999–40020 共 22 个操作号。预期 40000–40016、40018、40019 可转发，40017 事件及两侧越界值均拒绝。测试与请求入口调用同一个生产判断。非法 PID 参数应返回退出码 2。
真实 RPC：先在隔离环境启动服务端网关，运行 LumaPlayerServer1.1.exe --gateway-pid=<服务端网关 PID>，等待 LUMA_SERVICE_READY。再运行 LumaPlayerServerTest1.1.exe --gateway-pid=<客户端网关 PID>。预期两个未知请求各返回 NI_RPC_FAILED、一个预留后取消的请求返回 NI_RPC_CANCELLED，三条的代次、产品、请求号及操作号各自匹配。
本轮路由 22/22，真实 RPC 拒绝与取消 3/3。产品 101 通道请求产品 103 的账户查询时应返回 NI_INVALID_ARGUMENT，请求号保持 0，之后本产品通道仍可用。真实账户与 VIP 业务由独立 MySQL 和桌面账户用例验证；各请求耗时和恢复场景见 LumaPlayerTest.h。

本次实际结果（2026-10-19）：VS2013/v120 Release x64从原ServerTest工程重新构建，复用gateway-rebuild-20261017静态SDK及专用诊断宿主；0错误、0警告。使用common/LumaPlayerServer/LumaPlayerServer.exe运行新入口，4组PASS、选择9/9、RPC终态3/3，5个自建子进程均退出0。证据src/temp/LumaServerTestCleanup-20261019/verified；未重测账户、全量网络、媒体、压力或其他平台，未发布程序。
执行器验证：现有runner入口全部30项自检通过，新增955证明luma-server缺参数为NOT_RUN且不启动进程。另实跑3个反例：配置了不存在的EXE仍NOT_RUN/complete=false；探针退出0但无断言输出为FAIL；服务启动失败为FAIL且此前创建的诊断网关正常退出0。证据同根runner、missing-file、missing-assertions、failed-service，负例失败是预期，不记为产品功能失败或额外9项覆盖。

发布记录（2026-10-15 Windows x64 Release）
LumaPlayerServer.exe SHA256 90E8F90B20BA72A98E03D742A0A97CF9C24043DADB12BA7B44F3988B4C793884
匹配符号：common\LumaPlayerServer\symbols-LumaPlayerServer-20261015-gateway-v3.7z
发布核验：PE导入、RSDS/PDB GUID/Age、7z完整性/解压字节与客户端无网关签名私钥均通过；原厂libmysql缺PDB不冒充符号完整。

2026-10-16 最终发布验收（本节优先于此前历史未测状态）
T36精确发布回归：21套全部通过，含74项原生、3节点8客户端100轮压力、慢通道隔离、断线重连、30秒总恢复预算、真实IPC及上传下载；未测试跨物理服务器和长期耐久。
common-r2-gui：官方微信真实Wasm/TCPSocket/原生视频，共12项通过，错误数组为空；非法→真实登录→普通VIP0可见，男女声真实生成并进入8任务排程。冷定位2637/3981/4416ms，缓存定位1025ms，跨分片最长观测无进度1186ms；未承诺无缝或手机真机性能。
common-r2-cook-mesh：跨认证节点Cook/Account、媒体、入口故障恢复及手机会话替换通过。common-r2-luma：精确common的Qt标题/DialogManager注册VIP0、退出及登录通过。
另有Wasm ASAN/UBSAN46/46、CookWx自检210/210、AccountServerTest真实MySQL11/11通过，证据见NetWorkTest测试文档。
本次目标Windows Server2012 R2 x64：静态Unicode男声宿主和旧计时退路已验证；没有目标系统实机，实际运行证据来自开发机及强制旧分支。Ubuntu未交付完整构建/语音适配，Windows包不能直接搬过去。
该历史发布曾逐项核对程序/PDB及语音哈希；当前身份见common/NetWorkTest/测试文档.txt第七节及voice-runtime内正式manifest。仅保留当前产品符号包，14个旧包已随流程结束删除。未改用户INI/身份/媒体/正式数据库；13个本轮独占测试库已按INI精确名单清理，6个正式账号/VIP及Cook快照前后校验相同。
本工程发布字节：
LumaPlayerServer.exe SHA256 432A6DCEAABD931B06DDB0AA3D82B45D34B1CC674954ED0B9F1CE64853FF919B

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
LumaPlayerServer.exe SHA256=96DDA1926D94639DC659E0794588914120A040F5077CB5079228D2A97912E880
*/