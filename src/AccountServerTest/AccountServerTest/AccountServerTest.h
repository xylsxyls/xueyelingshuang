#pragma once
// 本头文件末尾收录测试运行方法、用例设计和历次验证记录。
#include <stdint.h>
#include <string>

struct AccountTestEntry
{
    int32_t m_id;
    const char* m_name;
    void (*m_run)(const std::string& path);
    bool m_stress;
    uint32_t m_timeoutMs;
    bool (*m_network)(const std::string& path, std::string& error);
};

// 新增ID从既有最大100之后追加，瞬时/压力由元数据独立标记
enum AccountNetworkTestId
{
    // 真实NetWork和Account C++账号功能闭环
    ACCOUNT_TEST_NETWORK_NATIVE = 101,
    // 真实桌面IPC和纯C Account
    ACCOUNT_TEST_NETWORK_DESKTOP = 102,
    // 四产品共用身份和独立会话
    ACCOUNT_TEST_NETWORK_PRODUCTS = 103,
    // 非法输入及取消边界
    ACCOUNT_TEST_NETWORK_NEGATIVE = 104,
    // 串行post责任和预留后反向提交顺序
    ACCOUNT_TEST_NETWORK_DELIVERY = 105,
    // 阶梯查询压力
    ACCOUNT_TEST_STRESS_QUERIES = 106,
    // 四产品混合读写压力
    ACCOUNT_TEST_STRESS_MIXED = 107,
    // 生产认证限额压力
    ACCOUNT_TEST_STRESS_AUTHENTICATION = 108,
    // 超载、取消和撤压恢复
    ACCOUNT_TEST_STRESS_OVERLOAD = 109,
    // 持续有效负载和资源趋势
    ACCOUNT_TEST_STRESS_STABILITY = 110,
    // 反复创建和关闭
    ACCOUNT_TEST_STRESS_LIFECYCLE = 111,
    // 独立账号服务重启
    ACCOUNT_TEST_NETWORK_RECOVERY = 112,
    // 测试设施正反判定
    ACCOUNT_TEST_NETWORK_FACILITIES = 113,
    // 原生Peer单执行者
    ACCOUNT_TEST_NETWORK_PEER = 114,
    // 禁用后的真实在线核验与隔离
    ACCOUNT_TEST_NETWORK_DISABLED = 115,
    // 两个独立账号进程共享权威
    ACCOUNT_TEST_NETWORK_INSTANCES = 116,
    // 单接口刷新压力和资源
    ACCOUNT_TEST_STRESS_REFRESH = 117,
    // 多来源刷新退出和新登录竞争
    ACCOUNT_TEST_STRESS_SESSION_RACE = 118,
    // 旧会话通知与新登录响应交错
    ACCOUNT_TEST_LATE_LOGIN_EVENT = 119,
    // 同机整组服务退出后的回环切换及旧节点回归
    ACCOUNT_TEST_NETWORK_LOCAL_FAILOVER = 120,
    // 跨产品撤权通知不影响本产品
    ACCOUNT_TEST_EVENT_PRODUCT = 121,
    // 跨产品拒绝响应不清除本产品身份
    ACCOUNT_TEST_RESPONSE_PRODUCT = 122,
    // 演示订单第五次才耗尽尝试
    ACCOUNT_TEST_ANSWER_BUDGET = 123,
    // SQL成本及参数隔离
    ACCOUNT_TEST_SQL_COST = 124,
    // 刷新回滚和连接语句生命周期
    ACCOUNT_TEST_REFRESH_FAILURE = 125,
    // 同一真实客户端的登录、状态及刷新分项耗时
    ACCOUNT_TEST_NETWORK_LATENCY = 126,
    ACCOUNT_TEST_EXECUTION_WAKE = 127,
    ACCOUNT_TEST_QUERY_PRESSURE = 128,
    ACCOUNT_TEST_NETWORK_PARALLEL = 129
};

/** 检查统一取消与单项固定时限，失败抛出由runner记录 */
void accountTestCheckpoint();

/*
测试程序 AccountServerTest 1.1
Release 构建生成 AccountServerTest1.1.exe，Debug 构建生成 AccountServerTestd1.1.exe。服务端发布目录只存放服务端运行文件、匹配符号、需求文档和开发文档。
数据库回归唯一目标为 MySQL 8.4.13。2026-12-06 Windows x64 Release 使用新建的隔离实例和有密码的 caching_sha2_password 业务用户验证首次连接。发布目录内的 AccountServer1.1.exe 初始化成功，独立查询确认 schema 6 和 11 张表。AccountServerTest1.1.exe 用例 1、2、3、4、5、7、12、130 均通过。
此前双版本回归属于历史批次，用例 1、2、7、130 在当时的两套隔离实例上各通过 4 项。

2. 查看和运行AccountServerTest。
AccountServerTest1.1.exe --list
AccountServerTest1.1.exe --help
用 --list 查看本次构建的用例，数据库用例使用隔离的本机 MySQL 8.4.13。
稳定ID为1至10、12至27、100至130，共57项（46瞬时/11压力）；旧密码迁移ID11已退役，新增130检查固定十万轮密码规则。--cases 127-129或--cases=127-129均可。--instant、--stress、--all与显式选择互斥。100等待真实180秒到期；长期压力参数不能随意用短测替代，正式压力规模见测试文档。
MySQL连接必须为隔离回环实例及测试端口，各用例创建自己的随机库。不要使用生产3306和正式账号库；INI中的连接凭据不放在命令行。数据/报告使用本批绝对路径和新的CSV文件。

3. 准备网关1.2隔离夹具。
使用NetGatewayTest现有NetGatewayFixtureSources.cmake准备测试专用凭据源码，同一批源码构建隔离NetServerManager、AccountServer、NetClientManager及Guard。AccountServerTest用/p:AccountGatewayFixtures=true和/p:NetGatewayFixtureGeneratedDir=<该批生成目录>构建；具体工程见NetGatewayTest的NetGatewayFixture*.vcxproj。把同批ClientManager/Guard和所需DLL放在测试程序旁。
AccountServerTest自身提供测试client-stack-host及四产品转发器，不再要求已删除的NetWorkTestNode/TestClient，也不依赖生产Cook等业务实现。默认产品路由由这些测试转发器验证；不能把它当成真实业务代码验收。所有外部夹具须通过selfcheck并采用测试scope，不能把正式网关改个名字混用。
本机开发回归命令（占位内容需换成实际绝对路径）：
AccountServerTest1.1.exe --cases 1-10,12-27,100-130 --mysql-config="<测试INI>" --data="<本批数据目录>" --report="<全新CSV>" --gateway="<隔离NetServerManager1.2.exe>" --account-server="<隔离AccountServer1.1.exe>" --stress-profile=development --duration-ms=10000 --stage-ms=3000 --cycles=4
当前进程捕获和资源曲线用例只在Windows实现；非Windows会明确拒绝这些用例，不能把未执行写成PASS。

4. 结果与收尾。
退出0且CSV所有选中项PASS才表示通过。报告保留ID、类型、层次、实际耗时和压力profile；附属CSV记录吞吐、延迟、资源及负载计划。短测不证明全天稳定，Node不证明微信实机。
测试只关闭自己持有的进程/stop文件/监视句柄，回调收敛后才释放监听器；随机库和日志留在本批目录，不按名字批量结束其他服务。最新本机结果和失败修复过程见测试文档第二十六节。


历史批次记录（文件名、依赖和摘要均对应当时的批次）

AccountServer测试文档

当前构建与测试入口：依赖由本工程version脚本通过CloudRebuild准备，Windows应用由VS/MSBuild编译，其他原生平台使用本工程CMakeLists。网关测试入口及参数见src/NetGatewayTest/NetGatewayTest/NetGatewayTest.h。以下带日期的旧记录中出现的build_standalone_gateway.py、build_gateway_test_hosts.py及publish_gateway.py属于当时的工具记录，目前已删除，不能再作为执行命令；没有同名的新位置。部署仍须核对同批SDK、运行依赖、符号与摘要，并保留配置、身份和用户数据。
版本：4.26
更新日期：2026-12-06
当前发布版本为 AccountServer 1.1（Windows x64 Release）。启动文件为 AccountServer1.1.exe，数据库客户端为同目录的 libmysql.dll 5.7.44。服务端与测试程序独立构建。
发布前的源码验证记录：固定十万轮增量已编译并完成56项回归（46瞬时、10压力），全部通过。本机真实登录样本29、31毫秒；上层调用接口不变，未发布common程序。详细结果见测试文档第二十七节。
2026-12-06密码规则增量（用户确认）：所有账号密码统一固定PBKDF2-HMAC-SHA256 100000轮；不选择旧轮数、不兼容或迁移旧密码校验值。新注册、登录、短信/第三方自动开户及改密使用同一计算函数，数据库iterations记录100000。下文60万轮及旧凭据升级属于历史记录，已被本条覆盖；本增量只改源码和测试，尚未发布common程序。
网关1.2阶段记录（本次固定十万轮改动前）：2026-12-06已按网关1.2接口整改Account、AccountServer及两个测试工程；Windows x64编译通过，AccountTest在Windows、Node Wasm32和Memory64各6项通过，AccountServerTest本机完整57项通过（46瞬时、11压力）。独立Account Wasm32/64生成包也已检查。仅为本机开发回归，不代表Linux、Linux ARM、macOS、Android、iOS或微信实机验收。本轮没有发布common中的EXE/DLL或符号，现有二进制仍是2026-10-26历史交付；当前源码结果见测试文档第二十六节。
历史说明：2026-11-08仅静态检查的限制属于上一批次，本轮已实际编译并执行上述测试。后文带旧日期的交付、临时目录和测试数量均为历史记录，不作本轮结果。

2026-11-08配套源码与当时待执行回归（历史，本轮结果见第二十六节）
用户本轮明确“不用测试，只自查代码”；没有启动数据库、网关、AccountServer/Test或性能负载，没有本轮通过率、延迟或吞吐结果，也未发布二进制。保留既有全部测试，不把历史通过覆盖到本轮。
用例7 Public account SDK and service ABI：原生绑定探针显式检查client；增加VIP_REQUIRED后AUTHENTICATED仍为1、普通查询传输失败仍保留登录、业务ACCOUNT_INVALID不清登录的独立断言。保留未绑定拒绝、递归提交拒绝、完整64位编号、提交失败取消、早到结果、prepared回调换代后禁止post/取消新代同号、旧响应断言。
用例7再次补充：基于真实服务产生的身份，分别模拟刷新传输失败、本地取消、STORAGE_FAILED、顶层结果码与RESULT冲突、错产品；旧查询必须CANCELLED且AUTHENTICATED为0，新发在线查询可恢复有效旧凭据。发送器探针对明确post拒绝检查仍在线，对post抛异常检查在线证明清除且等待回收。上述均是用例源码，未运行。
用例18 Shared authentication budget：保留跨worker每来源5/全池60及owner关闭后worker可用检查；补充来源第6次被拒绝后其余55次全局额度仍可使用，第61次拒绝，防止双额度部分扣减。
用例16 高等级VIP续时与到期等级隔离：增加等级0/-1但期限仍在未来拒绝、错误token仍为UNAUTHORIZED、恢复正等级成功、到期恰等于当前时间拒绝的数据库断言。测试只写自身隔离库。
用例19/21/22/23及工作池夹具：初始化有界邮箱，由测试owner调用实际dispatch；worker仍执行生产SQL逻辑。保留慢来源不阻塞独立查询、同根前序写不可被短查询越过、取消/停止/期限以及短信预留的断言。用例20改为按FIFO pop实际入口邮箱，检查3项原期限/校验/取消结果及没有额外完成，检查PostTask接纳和WaitForEnd结果。
以上用例源码已配套，全部未执行。后续先配套编译Account/三种网络提供方/CTaskThreadManager/Semaphore/LockFreeQueue/LockFreeHashMap，再运行7、16、18至23及既有会话/多产品用例，最后做真实登录/刷新/断线及压力。另须专门执行队列满、PostTask拒绝/部分启动失败与配置借用期、send内同步关闭、旧worker跨重连完成、提交后取消仍撤权、SQL构造/回滚分配失败等故障注入；还需覆盖认证CAS并发竞争、窗口到期、池/保护记录不足、提供商抛异常后的许可归还、根发布中途停止和响应编码失败保留提交效果；这些故障路径本轮仅人工静态推演，不冒充已有运行证据。
原生适配模板的探针是伪发送器边界用例，不等于三个真实NetSender提供方均已编译/运行；C ABI、Wasm32/64与目标设备也分别待验证。

历史发布状态：2026-10-26网络依赖更新已完成：自行重编src/NetSender及配套静态依赖，重新链接并发布64位AccountServer/AccountServerTest；45项功能、7项正式压力及实际common的5项回归通过。本轮未重编或发布Account客户端SDK、NetSender独立程序或其他网关产品；既有账号工作流仍已结束。最新交付见测试文档第二十四节。
2026-10-26历史网络依赖更新收尾状态：已结束。两处本批临时目录已全部删除；正式源码、可复用测试、common产物和公共SDK校验通过，正式文档及最新完整符号保留。

本轮测试职责及验收计划（2026-10-23）
历史首批记录（非最终状态）：首批formal-native共42项，35瞬时/7压力，40通过、2失败、0取消/未执行；107四业务混合和110持续负载出现RPC_UNAVAILABLE，正常服务进程仍存活，不能通过重试或放宽错误计数掩盖。106四档实际有效RPS=7.97/39.23/62.33/127.2，P99=141/128/171/218ms，全账目成功；真实180秒100通过。后续诊断批次见〈本流程临时记录，已清理〉，曾有一次诊断90秒混合通过，600秒诊断仍提前失败；不能视为正式修复或600秒通过。
两ABI正式双模块测试各15/15，通过实际101/102/103代理、同UID跨产品/设备、会话替换/刷新/退出/跨产品伪token拒绝、权益幂等和SQL断连/提交不明/缺元表/取消/原期限/恢复中停止。两ABI独立消息各27/27；静态Account.a与真实NI最终链接的消费者均运行返回0。CLI及报告反向检查7项通过，CMake两原生入口实际配置/编译链接通过；均不替代尚失败的原生混合及持续负载。
依据：用户明确要求AccountServerTest模拟客户端使用Account库完成账号请求/返回，并在本工程内保留接口压力测试；2026-10-23要求完整重读全部规范后按最新接口接入并测试。对应需求文档1.10的R12/R13/R14及V13至V21，遵循工程测试规范2.8、网络通信开发规范4.19。C1已确认，实施范围及隔离方案见〈本流程临时记录，已清理〉。

新用例稳定编号及开发前独立预期：
101 瞬时，NetWork＋Account C++经真实产品101注册/查询/购买/刷新/退出；用户1、已履约订单1、会话1的独立SQL计数一致，重复答案不增加权益。
102 瞬时，同一功能经纯C Account＋NetSender桌面IPC，使用独占客户端网关，预期同101。
103 瞬时，四个真实公共业务100至103，同UID各自登录、不同token和独立VIP；关闭一个实例，另三个继续成功，SQL用户唯一/产品槽独立。
104 瞬时，错误密码、缺字段/错误类型、损坏参数明确拒绝；有效登录后仍能查询；取消必须唯一终态，无不应发生的写入。
105 瞬时，同一Account先预留A/B再提交B/A，实际业务结果符合正文提交顺序；send下一层接纳与post入队不能代替业务成功，请求原号/代次唯一匹配。
106 压力，查询阶梯1/4/8/16客户端，准备和预热不计吞吐，全部发起最终对账，正常窗口无忙/超时/失败，按产品/接口记录实际有效RPS及全终态尾延迟。
107 压力，四产品混合查询/创建订单/答题及刷新，各产品持续进展，写入返回和独立SQL计数一致，重复履约不多发。
108 压力，生产认证限额不放宽，同根错误密码并发产生明确限流；有限成功、限流单列，撤压后已登录健康根查询成功。
109 压力，超过Account/网络在途预算明确拒绝，已接纳请求取消或正常唯一完成；不能将拒绝计有效吞吐，撤压后健康查询恢复。
110 压力，正式持续混合600秒，开发10秒；私有内存/工作集/CPU/句柄/线程每秒采样，发生器和账号服务分别记录；实际时长及曲线保留，不声称小时级稳定。
111 压力，正式32轮创建/连接/业务请求/关闭/销毁，开发4轮；旁路保持连接继续有效，关闭最终有界收敛，不依赖全局UninitAll。
112 瞬时，只重启本夹具AccountServer，原库/UID/权益保持，恢复后查询成功；MySQL连接恢复及事务故障另由既有5/8/24/27白盒验证，不能混称网络故障注入。
113 瞬时，进程捕获真实退出17、已存在日志拒绝覆盖、当前进程资源非零、输出文件写入期间可读；非法选择/缺报告/写失败不能产生空PASS。
114 瞬时，正式Peer单执行者路径与101同源账号断言，Account与Peer相互独立实例。
每条瞬时网络用例180秒总期限；压力按固定窗口加准备/收尾余量设置，不允许到期后继续发起。发生器在业务owner串行操作每个Account，网络线程仅投递有界邮箱。资源和进程捕获复用CSystem，运行用新随机测试数据库，独立网关/服务PID及新文件，正式INI和进程不接触。

2026-10-23 正式批次执行前固定标准：
开发期同机、同网关/业务/SQL配置、相同发生器，对隔离副本旧common服务与候选服务，各以1/4/8客户端跑10秒。旧服务有效RPS=7.9/39.5/60.7，P99=141/127/170ms；候选=8.0/40.1/57.6，P99=140/126/171ms。8客户端有效吞吐为旧服务94.9%，未以忙响应抬高吞吐。原始逐项计数见〈本流程临时记录，已清理〉。
本机正式查询阶梯1/4/8/16各30秒，有效RPS下限分别6/24/48/48（CLI --min-query-rps=6，乘min(实际客户端数,8)，16客户端不假定继续线性扩展）；正常接口P95≤500ms、P99≤1000ms，原总期限10秒。每组实际发起全部有唯一终态，业务成功；异常忙/失败/超时/取消均为0。混合90秒及持续混合600秒使用16独立账号/客户端，四产品各4个，32查询→1刷新→1订单→首次答案→重复答案为独立有序工作流；稳定窗口结束即停发，最多12秒完整结算，晚完成只进账目/延迟，不进入窗口有效RPS。SQL核对实际建单/首次履约计数，每个产品实际查询及答题均有成功样本。生命周期32轮，生产认证限流以3根各12次错误口令、每根一次仅一个会话变更、根之间重叠；必须出现明确限流并在撤压后查询成功。
资源每秒对账号服务及发生器采样私有内存、工作集、累计CPU、线程和句柄；服务稳定窗口末相对预热后的初样本，私有内存增加≤64MiB、句柄增加≤32、线程增加≤4。保存全曲线，不把末值界限宣称为无限期无泄漏。服务内部队列未公开，报告标not_publicly_observable；客户端实际在途峰值另列，不伪造服务端队列值。直方图固定10001桶，所有终态及停止发起后的结算样本均进入延迟。定到达速率可用--rate，计划未发出与实际发起分别记录；本轮正式使用闭环并发，不声称达到未测到达速率容量。
正式覆盖：1至27白盒、101至105/112至114真实功能、100真实180秒，以及106至111上述压力；Linux/原生32位完整压测/GUI或微信真机另列未执行，不能由x64/Node结果代替。发布仅64位AccountServer/Test及匹配运行闭包，原厂libmysql与正式INI保持原字节。

历史整改前覆盖缺口（已由后续真实网络/压力用例补齐，保留原定位记录）：AccountApiTestCases.cpp的BuildAccountRequest调用真实Account客户端，但ExecuteAccountRequest随后直接调用同进程accountServiceExecute，再复制响应；这是SDK与服务核心集成，不是独立AccountServer进程的网络接口验收。AccountRaceTask等直接操作数据库的并发用例属于白盒。当前AccountServerTest.cpp的--stress仅选用例100真实180秒VIP到期，不产生接口并发负载，不能计作接口压测。外部NetWorkTest/Node旧批次网络结果保留原范围，不代表本工程已有真实客户端或压测用例。

测试工程定位：
AccountServerTest拥有账号相关的真实客户端功能、接口压力、性能及持续稳定性用例、断言和报告，使用生产Account公开C++/C接口及调用者正式收发方式；同一个核心测试设施服务开发期和正式批次。真实链路为AccountServerTest内客户端Account实例→所选NetSender/NetWork门面→真实网关→公共业务服务100/101/102/103→受认证内部子RPC→独立AccountServer进程→隔离MySQL→真实响应→Account解析及状态更新。普通客户端不直连内部服务0，不能绕过产品转发来简化压测。
保留直接调用服务核心/数据库的白盒测试，用于密码向量、事务、schema和受控故障等细节；与真实网络类分别标记。特意发畸形包的负向用例可以绕过正常SDK组包，但不得借此替代正常客户端路径。Wasm/Node和通用网关组合仍复用现有NetWorkTest设施，账号主要断言和负载不能仅存在于外部脚本。不新建AccountTest、AccountServerTest/scripts或自建.props。

必须新增或补齐的场景分组（此处是需求目录，不是已分配的程序用例ID）：
1. 真实账号功能收发。注册、重复账号、正确/错误密码登录、在线状态/授权、VIP及产品策略、演示订单创建/换题/答题/重复履约、刷新、退出和重新登录。每步核对返回码、字段类型/内容及Account公开状态，关键写入用独立数据库只读断言核验，不能只看发送成功。手机绑定、短信/微信/QQ及三步改密区分生产渠道未配置的明确拒绝和受控提供商夹具；夹具不算真实厂商上线证据。
2. 多客户端和四业务隔离。同进程多个Account/网络句柄与多个客户端进程，重叠局部ID、高32位非零ID、不同device及乱序返回；同UID四产品各自登录、VIP/令牌独立，关闭/取消其中一个不影响其他。不同负载客户端默认用独立账号/设备，避免无意互踢污染性能样本；同账号换机竞争另设有明确预期的场景。
3. 边界和安全失败。跨产品token、伪造来源、空/短/损坏/超长消息、错误字段类型、无权限/过期/旧token、重复或迟到返回、取消/超时/断线与代次切换。验证拒绝真实、唯一终态、没有状态复活或非预期落库；记录随机种子及失败输入，不记录密码/token明文。
4. 单接口负载曲线。轻查询、注册/登录KDF、写订单分别测单客户端基线、阶梯并发及固定到达速率；设置客户端最大在途数，记录计划与实际发起差距、发生器丢失/延后样本及拒绝。正常认证性能保留生产单根/全池限额，限额内样本和专门触发限流的样本分开；不能通过扩大worker、增加product或关限流制造吞吐。预置账号、真实登录及令牌维护有明确阶段，续期流量如在测量期发生须计入。
5. 多业务混合读写。四产品同时产生真实在途请求，按预定比例组合状态查询、登录/刷新、订单及退出，逐产品/接口检查有效吞吐、尾延迟与进展。受控并发同单履约、同根写后读、刷新/退出/换机核对唯一写入、顺序和最终权威状态，不能只比较总平均速度。
6. 容量边界、超载和恢复。覆盖请求/完成/事件队列及连接/在途预算边界；超容量时明确忙、限流或有界背压，取消/停止通路可用，无持续CPU空转或无限队列。撤压后在预定窗口内核对健康查询延迟/成功率、队列和资源恢复；超载期间的预期拒绝不能冲抵正常容量内的异常忙。
7. 持续混合负载和资源趋势。固定预热、稳定运行、冷却/回收观察窗口，采集吞吐、延迟、CPU、内存、线程、句柄、队列及在途数的时间序列。区分有界缓存平台期和持续增长；令牌过期、VIP期限边界和周期清理纳入相应长测。具体时长由方案预先确定，短测不能证明数小时或全天稳定。
8. 连接和对象生命周期压力。反复创建/连接/断开/销毁多客户端，连接失败、部分初始化失败、取消风暴和压力中关闭；只关闭本用例拥有的实例。检查其他产品仍有进展，已接纳请求结算、工作者/句柄回收及最终有界停止。
9. 压力下依赖故障。受控慢根/KDF/提供商、MySQL锁等待/断连/不可用/恢复、业务或账号服务退出/重启；验证健康根进展、总期限/取消、原子性、提交回执未知如实报告且不自动重放写操作，恢复后产品会话和权益仍正确。故障注入只面向本批独占进程和测试库。
10. 测试设施反向自查。服务异常退出、无响应/卡死、测试客户端崩溃、请求无终态、超时/取消、报告目录不可写或报告缺失均必须形成明确失败或取消记录，不能空选择成功、吞掉失败或因子进程退出便自动判通过。超时保留可用诊断/转储，核对进程归属后回收。
11. 网络4.19发送责任和早到回调。post只证明复制入队，send返回NI_OK证明到下一责任层接纳；JS send必须await Promise，业务结果仍等真实回报并由Account处理。提交前完成请求上下文登记，安排结果早于post返回/Promise完成及同步send内部推进的时序，不能丢回报、重复完成或被返回后的状态覆盖；C++/C/Wasm适用路径都测。GUI/协议回调/poll内不能同步send，拒绝未接纳输入且不崩溃。
12. 正文提交保序和原期限。同实例同目标同健康代次，反向预留A/B后先提交B再A，应在服务接收端看到B/A而回调仍为原号；同生产线程混合send/post先提交先到，背压不被后提交越过。不同线程不虚构全局先后，异步服务完成不要求同序。覆盖原期限包含排队/同步等待、未交协议超时不迟发、可能已发错误不自动重放，核对原业务号/产品/代次及高位。复用NetWorkTest相关用例90/91/97至99和Wasm --sender-delivery的通用证据，但账号实际请求/状态断言仍归AccountServerTest，不直接把其通过算作本工程通过。
13. 提供方线程矩阵及收敛。桌面/Peer只由所属执行者使用；NetWork多生产者只访问其许可接口，同一Account仍由唯一业务执行者访问，跨执行者回调先有界复制。准备/配置/连接/释放不与业务并发；停止并加入生产者，再关闭、推进/观察至回调/I/O终止，最后owner释放。正常本地关闭/显式取消与远端失联分别期待CANCELLED/UNAVAILABLE类终态，不把底层原因覆盖本地意图；任一实例关闭不得破坏其他实例。Account16等待、网络128请求/同步票据、桌面Hub/网关容量分别测边界，不关生产限制来完成压测。

压力参数、度量与判据：
每个压力用例先登记真实平台/硬件、架构/配置、库与程序路径/哈希、网关/数据库配置、worker和容量、数据量/消息大小/操作比例/种子、预热/稳定窗口/冷却、并发/到达速率/总量/时长、请求总期限及终止界限；不得在运行后为通过而放宽。
同硬件与配置下先记录空闲和单客户端/低负载基线，再提出容量内最低有效成功吞吐、p95/p99端到端延迟、错误/超时率、资源及撤压恢复目标，在开发方案/正式批次执行前固定。基线仅为参照，不能把旧实现已经很慢作为达标理由；由AI依据实际承载提出具体值供方案核对，不要求用户凭空决定并发数字。超过约定容量允许明确有界拒绝，不能承诺无限访问仍全部成功。
统计按接口、产品及负载阶段分组，分清计划到达、实际发起、网络接纳、有效业务成功、预期业务拒绝、限流/忙、网络/服务失败、超时、主动取消和结束时未完成。每个已登记请求都有唯一关联和终态，区分原请求/后续迟到结果，提交/成功/落库账目可核对；传输NI_OK、发送量和BUSY均不算有效业务成功吞吐。预期拒绝可令负向用例通过，但不得计为正常容量的成功处理率。
响应延迟至少输出p50/p95/p99/最大值，按各自样本量明示成功与失败/超时分布；从实际发起到Account完成响应含网络/服务排队，固定速率另记录计划发起到完成以暴露发生器积压，未完成/超时不得从分布和失败率静默消失。吞吐分母采用明确稳定观察窗口，并计入该窗口内应完成而未完成的账目；冷却完成的请求不能倒灌为窗口内吞吐。不能只统计快响应而隐藏尾部等待。
采样AccountServer及必要网关/业务/发生器的CPU、私有内存/工作集、线程/句柄、连接/队列/在途峰值和趋势；可用时记录数据库锁等待及诊断。报告能区分服务瓶颈与发生器/网关/数据库瓶颈，发生器饱和或预定负载未达到时标明未达到该负载验收条件，不宣称测得服务极限。资源阈值依据基线/约定，缓存稳定后仍持续增长须定位。
容量内正确性、约定吞吐/响应目标、稳定性和收尾都满足才通过；崩溃、死锁、无界队列/资源增长、请求失踪、错误身份/权益或重复写入均失败。过载用例还必须满足可控拒绝及撤压后恢复。只看无崩溃、平均耗时或总发包数不足以判通过。

入口、登记和执行状态：
新增用例按测试规范使用单维稳定数字ID，在开发方案中预先登记中文名、瞬时/压力属性、输入、独立预期、超时和证据；不重排/复用现有1至27及100，长等待100保留其到期语义。--cases、--instant、--stress、--all使用同一登记、调度、断言及报告，压力内部用CTask管理自有工作者。真实进程/网络相关短功能测试可为瞬时，持续高并发/资源观察必须归压力。
AccountServerTest必须能以明确参数消费匹配的AccountServer、网关、四业务程序及独占数据库配置，进行有界就绪/退出检查；不能隐式使用正式INI、正式数据库、正在运行的用户网关或私有旧SDK路径。共同夹具可复用，工程内必须实际登记/选择并判定账号功能和负载用例，不以发起外部脚本代替本工程测试职责。
本轮真实接口压力/性能/持续稳定性是必需验收项；运行规模在C3/C6明确。前期C1仅放行需求所列B01至B04的最小基线，不自动执行压力或新增实现。现阶段：新增真实网络用例实现0、压力实现0、执行0；性能目标数值和新增程序ID待方案确定，不填假通过。后续报告区分实际执行的瞬时/压力、通过/失败/取消/未执行，缺少约定压力批次则整体尚未验收完成。

接入批次身份：网络测试文档4.43描述2026-10-23完整重编安排，但本次读取时其引用的发布清单-20261023-完整重编.json尚不存在。不能以该标题宣称新批全部发布。实际执行前须核对完成清单、源/头/库及依赖摘要、生成JS/Wasm配对和本批SDK元数据，明确采用哪一已完成批次；发现并发更新则停止身份不一致的组合，不混用旧C++布局。此处只记录读取时事实，不推定他方尚在运行的具体命令或结果。

以下一至十一节保留历史批次及其实际复现入口；其中旧网络模块、旧接口/脚本和“本轮”仅指当时批次，不作为本次最新4.19接口、AccountServerTest职责或压力验收依据。

一、2026-10-21及更早批次范围与结论（历史）
2026-10-21 本轮最终结果：新网关SDK适配、产品会话隔离与schema6升级完成，AccountServerTest --instant 27/27 PASS，0失败/取消/未执行（所选瞬时集）。用例26追加100/102与101/103四产品各自device并存检查；12追加成功改密的账户级撤权效果断言。真实初版新网关＋本轮AccountServer＋实际LumaPlayer101/PdfReader103/SplitViewer102代理＋生产独立双Wasm为15/15 PASS；只用随机新库和独占回环MySQL，所属服务与MySQL均正常退出。未运行长期100、GUI、手机/微信真机、其他OS、真实第三方/支付、跨节点故障迁移以及A07媒体新HTTP请求全链。
原生报告src/temp/AccountGatewayIntegration-20261021/instant-final-fk/results.csv。26在仅做网络适配的旧会话逻辑上先FAIL，日志baseline；修复后原生27项通过。16/17及4的旧夹具曾借A产品token读取B产品，现改为同账号在B实际登录，保留原VIP/策略/订单隔离断言，不能通过放松产品校验维持旧测试。schema5升级27独立声明旧表/FK，测试旧5和四种中断布局，验证原token/密码/UID/设备/代次/期限、VIP及履约订单、11张InnoDB表和重复启动；不是只测新库。最终审查再补未知旧FK负向检查，unknown-fk-baseline先FAIL检出潜在级联删token风险；修复后明确拒绝未知FK，原token/父槽及schema5标记保留，恢复预期FK后仍可正常升级。
网络报告network-final-fk/integration/result.json，共15项，含原12项恢复/履约覆盖及新增3项多产品真实转发；101/103各自phone/PC能并存，101 App换成同产品小程序仅撤101手机，真实通知带product，刷新/退出/旧token重复退出不影响103，复制101授权给103根被拒绝。账户级通知通过原生服务效果验证，真实短信改密通知网络全链未测。原生同库双对象/新endpoint证明凭据不绑业务端点，不代替多账号进程或跨节点HA。
网络实测使用src/temp/GatewayArchitecture-20261020/test-hosts/attempt-06/NetWorkTestNode.exe，三业务代理本轮以同新SDK重编；旧20261017网关不是本轮集成证据。第一轮启动前发现源调用者目录没有组装常量，随后根NetWork模块缺消息导出；保留network-check及network-check-02失败记录，最终改用common/CookWx/project/network完整配对双模块。缺消息导出的公共SDK没有被修改/替换。network-check-03首次通过15项后，再从delivery实际候选目录启动EXE并加载其配对双Wasm，network-final-fk仍15/15，通过报告新增网关及双模块身份；重复执行不累计用例数。该历史批次最终Wasm身份见delivery/manifest.json；Node调用者只提供原始socket/随机/时钟和薄ABI，协议/账号仍由C++执行。没有把测试宿主当微信真机。
交付为src/temp/AccountGatewayIntegration-20261021/delivery隔离候选，common正式EXE/INI及正式MySQL未动。EXE实际非系统导入为MysqlCpp.dll，该DLL隔离连接器内部zlib；本轮为既有publish_gateway.py补AccountServer依赖闭包，delivery-audit-final-fk/release.json为audit-only且EXE/PDB匹配、原厂MySQL保留。不是发布报告。服务SHA256=533BAECBC87A8F8E41C5ECA5BA1B9FF89AAFA35FBDAA92063133A7899783930A，测试程序SHA256=C2EFFD8497206F1406E7573F616CB289DD539E36E94B175B4C99B16A79B52334。
复跑真实新网关入口：node src/NetGatewayTest/NetGatewayTest/account_recovery_process_test.js --gateway=<当前NetWorkTestNode.exe绝对路径> --account=<候选AccountServer.exe绝对路径> --service=<SplitViewerServer.exe绝对路径> --luma-service=<LumaPlayerServer.exe绝对路径> --pdf-service=<PdfReaderServer.exe绝对路径> --module=<完整配对NetWorkAPI.js绝对路径> --account-module=<AccountAPI.js绝对路径> --mysql-config=<独占回环MySQL INI绝对路径> --mysql-client=<mysql.exe绝对路径> --output=<不存在的新绝对目录>。调用者ABI桥使用common/CookWx/project/network的完整组装文件；要求匹配factory/Wasm目标、导出和摘要。不使用正式配置或正式3306库。

2026-10-21 新网关接入开发期独立预期（执行前登记）：申请A01-A12按账号业务归属评审。新增瞬时26：101/103分别使用独立桌面和手机设备标识仍共用UID，跨产品token不得换产品使用；同产品换机只撤该产品同类别，刷新不撤另一产品，新合法端点/账号实例可用原有效产品token恢复身份。先在仅适配新SDK的原会话逻辑上执行26，记录缺陷基线，再实现产品分槽、旧MySQL会话升级和产品范围事件并复测。新增瞬时27：独立构造真实schema5两产品共享槽及四个DDL中断布局，升级后两个原token均有效且不能跨产品使用，UID/密码、VIP与已履约订单不变，重复启动及表数量/外键保持；不以新库初始化代替旧库升级。原1至25的密码、订单、FIFO/取消/预算/故障恢复覆盖继续保留，实际执行和新schema升级用例结果随后归位；此段不表示已经通过。A07独立HTTP委托须先具备可认证的无旧父RPC后台SERVICE契约，不得伪造角色、保活旧parent或让网关增加账号业务规则；本轮未取得该通用能力前不声称媒体已接通。

2026-10-20 AccountServerTest脚本目录归并：最后三个Node文件均已从AccountServerTest移出，scripts目录已删除；两个跨进程联调入口归入现有src/NetWorkTest/scripts，单用途MySQL故障代理原样合入account_recovery_process_test.js，不再单独保留mysql_fault_proxy.js。服务入口仍导出随机本地测试INI及伪造改密探针，全部NetWorkTest/CookWxTest调用方和文档路径已更新；AccountServerTest只承担原生C/C++测试及其既有构建，未改变产品或网络架构。
本次实际验证：从新位置执行协议2服务重启1/1 PASS，以及协议3生产双Wasm＋真实TCP/MySQL＋common AccountServer/SplitViewerServer恢复12/12 PASS，所属服务及独占本地MySQL正常退出。共享夹具检查通过：导入无CLI副作用、随机新库/禁止覆盖、7类非法INI拒绝、非法CLI拒绝，生产Wasm消息编码的两个改密操作字段及三类失败检查均通过，临时敏感缓冲擦除；该夹具探针的传输不冒充真实改密厂商联调。代码对比确认服务/恢复断言与故障代理逻辑保持，全部旧代码路径引用已清零，目录不存在。证据src/temp/AccountTestLayout-20261020：changes.json、helpers-result.json、service-result.json、recovery/result.json及日志。本轮未重编/覆盖common程序，未重复原生25项或长期100、GUI、微信真机和其他OS。

2026-10-19 迁移完成后清理：按用户确认，现有账号已在MySQL，离线迁移工具不再承担当前任务。删除src/AccountServer/scripts内三个脚本及该空目录、src/AccountServerTest/scripts/mysql_migration_test.py；移除仍依赖旧SQLite导入的三个历史Cook启动/测试夹具。该阶段曾在账号测试中保留三个Node文件，现按2026-10-20记录归并至NetWorkTest，账号测试已无scripts目录。Cook Redis核对工具所用MysqlClient与identifier实现原样移入工具自身，AST逐项核对相同，去掉对迁移目录的反向导入；ConfigParser复用已读取的当前Cook INI，无额外脚本。旧迁移工具及测试的代码调用引用已清零。
本次验证：新建独占本地MySQL/Redis，Cook核对工具5组检查通过，覆盖二进制快照含NUL/非UTF8/空值读取、实际备份/同步/读回/RDB落盘及其他键保持，Redis较新版本拒绝覆盖、已有备份/报告拒绝覆盖、缺MySQL配置和非法标识符拒绝。当前common AccountServerTest用例11/13实际2/2 PASS，证明MySQL内历史密码兼容和schema升级仍可用；当前common AccountServer＋独占NetWorkTestNode的服务注册/停止/重启/新端点1/1 PASS，所属进程退出0；MySQL与Redis均正常关闭。三个保留JS语法检查通过，原生--list仍列出1至25和长期100。
范围：仅清理脚本、修正旧SQLite注释并同步说明，不重编或覆盖common EXE/DLL，不操作正式数据库、账号或配置。未重复完整25项、协议3恢复12项、长期100、GUI、微信真机或其他OS；前几批结果保留其原执行范围。首次报告收集使用Python系统默认GBK读取UTF8服务报告而失败，已显式按UTF8读取同一份原始通过报告并补完剩余审查，没有修改业务断言或重写服务结果。证据src/temp/AccountMigrationCleanup-20261019：changes.json、result.json、native-results.csv、service-result.json及各日志；删除前文件保存在该批次before目录用于核对。

2026-10-19 用户明确范围补充：Account、AccountServer和账号测试。Account库scripts仍为四个标准文件；账号测试scripts由6个收拢为4个，删除mysql_test_config.js、password_route_probe.js，将两项共享夹具合入现有account_service_process_test.js，更新恢复测试、桌面网关、Luma及Cook测试引用。该阶段曾保留迁移工具与旧名入口；用户随后确认迁移已完成，现已按本节最新记录删除离线迁移及相关历史夹具，网络故障注入和独立进程覆盖继续保留。
本次实际验证：common AccountServer＋独占NetWorkTestNode完成协议2服务注册/停止/重启/新端点1/1 PASS；common AccountServer＋SplitViewerServer＋生产双Wasm＋真实TCP/MySQL完成协议3恢复12/12 PASS。各批使用新建独占本地MySQL，最后mysqladmin正常关闭，未接触正式数据库或已有进程。共享夹具检查通过：导入无CLI副作用、7类非法配置拒绝、随机新库与禁止覆盖、非法CLI拒绝；生产Wasm消息编解码检查覆盖两个改密操作的字段及三类注入失败，敏感缓冲均擦除。该探针检查的传输为夹具，不冒充本轮真实账号改密链路验证。
重启测试先检出隐式协议默认值已变化，补充明确协议2；随后旧5秒退出上限检出超时。独立诊断实测两次自然退出为5031/5025毫秒且退出0，最终入口采用与恢复测试一致的12秒有界等待并记录耗时，复跑两次停止为5033/5027毫秒、网关21毫秒，全部退出0，新服务端点由2增至3；保留初始失败与诊断日志，未删除失败证据或更改成功码要求。证据src/temp/AccountScriptCleanup-20261019/scope-followup：helpers-result.json、service-final-result.json、recovery/result.json及对应日志。本次仅修改脚本和说明，未重编或覆盖common程序；未重复数据库25项、Linux、GUI或微信真机验证。

2026-10-19 Account scripts精简：账号库目录由13个文件收拢为原有四个标准构建文件。删除8个冗余脚本/配置文件，Wasm ABI链接源移至Account/src/AccountWasm.js；原生/Wasm自测并入既有CMake与NetWorkTest Wasm runner，Node测试加载器并入既有read_wasm.js。该阶段曾保留AccountServer迁移工具，现已按本节最新记录清理；独立进程测试、CloudRebuild公共Wasm工具链和其他库的既有接口保留。
本次验证：Windows x64 Release的AccountSdkSelfTest实际编译并返回0；Account生产和诊断分别在32/64位通过同一正式CMake入口实编，诊断自测均返回0，生产导出不含accountSdkSelfTest。正式rebuild_Account.py的32 wasm release only入口构建成功，SDK配对通过；84个生成账号常量与原输出逐项一致，缺必填常量与冲突值均拒绝。NetWorkTest现有runner的原网络Wasm模式46/46通过，CookWx账号/VIP受影响自测10/10通过；正式CloudRebuild构建契约13/13通过，覆盖非法参数、目标/配置不配、缺工具/依赖、错误第三方ABI、中途回滚以及干净32/64别名构建。
验证中的工具路径由本轮隔离调用显式指定；不将这些temp路径设成正式工具依赖，不替代CookWx R4关于默认外部工具链的记录。初次Node组包检查与SDK重建重叠，被现有构建锁拒绝，串行复跑后10/10通过；首次原生fixture缺SDK库搜索路径，补齐真实SDK链接配置后通过，未修改产品断言。证据src/temp/AccountScriptCleanup-20261019；该批次不重复账号数据库25项和真实进程12项，也不将历史结果计为该批次执行；范围补充阶段的新进程验证见本节开头。原生正式程序和common已发布运行组合保持此前验证身份，未执行Linux、GUI或微信真机。

2026-10-19 Account纯客户端与服务端边界拆分：已完成并发布。Account源码、公开头及DLL/LIB/Wasm均只含客户端；accountService*及服务端类型、数据库和认证实现移至AccountServer。移除Account服务端构建开关及AccountStorageTest.props，服务端测试直接编入AccountServer拥有的八个服务源；只有客户端集成测试另链接纯客户端Account。
实际构建：Windows x64 Release、VS2013/v120，使用NetInterfaceVendorSdk-20261019已准备的真实静态SDK，在本轮独占SDK中重编Compress及Account客户端LIB、AccountServer、AccountServerTest；Account客户端DLL按真实动态接口重编，保留全部24项既有C/C++导出，无accountService*。DLL使用LumaPlayer、PdfReader、PdfReaderServer和SplitViewer原有NetInterface依赖，四个发布目录各自实际加载并创建/销毁客户端成功；不把不同产品原有Account.dll链接方式视为相同。Account.cpp同源原生自测返回0，LIB/DLL对象均只有四个客户端源。
CMake补充：Windows CMake3.31.6＋NMake/MSVC18，导入同一真实预编译静态SDK，实际调用AccountServer与AccountServerTest原有CMake入口，两程序及纯客户端Account均编译链接通过。没有以空目标或替身实现替代SDK；此验证不代表Linux编译或全依赖源码重建。最初隔离组合发现公共include中的DLL宏优先于静态SDK，已在本次服务CMake去除错误的公共头优先级，复编通过。
业务回归：隔离独占MySQL5.6，实际--instant 25/25 PASS、0失败/未执行；common发布版再次25/25 PASS。新增25覆盖直接ProtoMessage登录注册请求及响应、未知可选字段、UINT64时间、与NetInterface消息ABI互通，以及错误字段类型、内嵌NUL与损坏编码拒绝。首次动态消息回归检出Variant(std::string)默认为BLOB引起六项失败，修正为显式STRING后原失败及全部相邻用例通过，未放宽断言。正式服务--initialize-only对同一隔离测试库运行成功。
Wasm：Emscripten3.1.74，32位Release经既有CloudRebuild Wasm驱动及Account/scripts/CMakeLists.txt实编；64位Release为保持公共SDK默认32，直接调用同一正式CMake入口在独占目录实编，并使用project64已验证的NetInterface配套。32/64的Account.cpp同源诊断自测在Node24均返回0；common/CookWx/project及project64的正式Account模块也分别实际加载、设置连接及释放通过，无服务端导出。两个独立堆与协议职责保持。
发布后真实进程：实际common AccountServer＋common SplitViewerServer＋独占NetWorkTestNode＋common CookWx生产双Wasm，经真实TCP/MySQL完成12/12检查。覆盖102产品高等级续时/幂等、跨产品隔离、事务/提交断连、原连接恢复、缺元表拒绝、取消、原总期限、登录/状态/退出/重登及恢复中停止；全部所属进程和隔离MySQL正常退出。Node宿主验证不等同微信真机。
发布：common/AccountServer更新服务及测试程序；四个桌面发布目录增量更新Account.dll；common/CookWx/project和project64只更新AccountAPI.js、Account.wasm、生成常量与连接配置中的Account摘要。include同步客户端和CorrespondParam源头头文件并移除旧Account/server；lib同步x64客户端DLL及导入库。AccountServer.ini、原厂libmysql.dll、正式数据库及其他产品业务源码/配置未修改。匹配符号归档为symbols-AccountServer-20261019-client-boundary.7z和各客户端目录symbols-Account-client-20261019-boundary.7z，PE/PDB身份及7z完整性已核验，旧符号保留。
实际部署SHA256：AccountServer.exe=ec81d92b1a5cc487a9eb6be2f4347b04d989668cc07a488f0e163f0dc377ecdb；AccountServerTest.exe=e2ac4fb3766f47cf6ef3270316ef8497ddf1599d58f306086a408407d2fbd0b1；Account.dll=874d06a46cebb7cbaa9d1ddd0d1eaa8b6ffcf4eb1c286d431ed0416e4e3a0b3c。发布备份、依赖审核与哈希见src/temp/AccountClientBoundary-20261019/release；发布版CSV见reports-published/results-instant.csv，真实进程证据见network-published/result.json，客户端、Wasm和CMake日志同任务目录。
本轮未执行真实180秒用例100、长期压力、GUI/微信模拟器或真机、Linux/macOS/移动端原生构建及真实外部提供商。没有上传微信云端、替换远端进程或迁移正式数据。

以下为历史批次记录；其中“服务端版Account”和对应构建开关已经由本次拆分替代，不作为当前入口。

2026-10-19 Account自建属性表移除：删除AccountStorage.props及空dependencies目录，DLL/LIB直接保存原有存储开关、八个服务源、宏和校验；原生同源自测改为生成隔离vcxproj，不再生成自建.props。未改业务、公开接口或Wasm源码，未重新发布common程序。
实际验证使用VS2013/v120、Windows x64 Release，以及NetInterfaceVendorSdk-20261019/sdk已准备的匹配静态依赖和头文件；直接构建正式Account工程，输出均在新隔离目录。默认客户端LIB和DLL各只有四个客户端对象，显式AccountEnableServer=true的服务端LIB有四个客户端及八个服务端对象，三种构建通过；DLL的C ABI创建/设置连接/销毁通过且不导出accountServiceOpen。实际执行更新后的run_native_self_test.py，Account.cpp同源自测返回0，临时工程仅四个客户端对象且输出目录没有自建.props。
工程求值共34项通过：DLL/LIB分别检查Debug/Release、Win32/x64的默认关闭和显式开启组合，以及ACCOUNT_ENABLE_SERVER=true/false/1/0/ON/OFF、MSBuild属性覆盖环境值和两类非法值拒绝；同时核实源路径存在及服务宏只在开启时添加。Debug/Win32只求值，未编译运行；服务端仅编静态库，未运行数据库或完整AccountServer，不把旧业务、网络、Wasm测试计入本次。证据src/temp/AccountPropsRemoval-20261019/results.json、各构建日志及selftest/result.txt；验证脚本仅临时注入打印配置的inspect.targets，未引入替代的正式属性表。

2026-10-19 Cini构建入口整理：删除Cini额外原生分支，Account原生服务端改用预编译Cini，AccountServerTest补齐直接包含该库的头文件路径。只改CMake/文档，不改业务实现、公开API、Wasm构建脚本或正式程序；没有重新发布，也不将此前24项/网络批次计为本次执行。
本次使用临时CMake3.31.6、VS2013/MSVC18和NMake，原Account CMake及源码复制到隔离fixture；外部NetInterface/NetWork/MysqlCpp使用只提供既有SDK头文件的接口目标，Cini使用gateway-rebuild-20261017的真实预编译静态库。Account服务端全部源文件编成Release x64静态库，随后实际链接消费者并验证Cini内存INI读取，均成功；生成项目不存在Cini编译目标，日志无Cini.cpp编译。此隔离验证不代表完整AccountServer链接、数据库业务或生产依赖全链通过。
配置检查：静态Debug选择Cinid.lib，动态Release/Debug分别选择Cini.lib/Cinid.lib且不链接.dll；移除隔离Cini头后，客户端仍配置成功且不链接Cini，服务端明确提示先准备依赖。Debug/动态组合只配置，未编译运行；Linux/macOS路径选择只源码核对，未实机编译。初次测试工具不支持旧VS2013生成器，改用同编译器的NMake；链接列表检查初版未处理末尾空项，修正测试判断后通过，未修改业务代码规避。
Wasm实际构建：复用Emscripten3.1.74，执行既有build_wasm.py --wx，Account.js/Account.wasm生成成功，build.json仅列四个客户端源文件，无Cini或数据库。此次未执行Wasm运行期、网络或数据库回归。历史证据根src/temp/CiniCMakeCleanup-20261019曾包括configure/build日志、fixture、CiniLinkProbe及wasm/build.json；2026-10-23按用户指令结束Luma工作流时已整体删除，此路径只作历史批次标识，不再是可读取材料；当前账号工作流的证据及文件未清理。

2026-10-17连接恢复及SplitViewer/Cook申请批次（此前发布）：Windows x64 Release/v120，使用今天gateway-rebuild-20261017已发布网络静态SDK重新链接；AccountServerTest最终24/24 PASS、0失败/未执行，运行合计40204毫秒。原1至23完整回归，新增24针对四个公开句柄真实空闲过期后的登录和状态恢复；旧实现先执行24为FAIL。最终报告src/temp/AccountRecovery-20261017/reports/final-current-sdk/results.csv，common发布版24复测PASS。
实际common AccountServer+common SplitViewerServer+隔离测试网关+生产双Wasm，通过12项传输故障及102高等级检查；common AccountServer+common CookServer+CookWx正式双模块通过8项真实TCP/Cook业务检查，明确增加密码登录/状态/退出/重登。分别见reports/final-published-transport/result.json和reports/final-cook-published/result.json，报告中的目标服务哈希与最终发布一致。GUI、手机实机、远端账号和真实支付未测；不把Node宿主当作微信模拟器。
正式INI、原厂libmysql.dll、既有符号包和正式数据库不动。当前服务/测试程序及匹配符号已发布，审核release-current-sdk/release.json；旧程序按实际增量备份。早期用旧私有SDK运行的中间结果并非当前最终身份，发现同日公共网络发布后已刷新26个静态依赖和头文件、重建并重跑上述当前批次。

上一批公共网络发布记录（保留原结论）：
2026-10-17后续完整发布：gateway-rebuild-20261017已用Account3.3已验证源码快照及新网络静态SDK重编AccountServer/AccountServerTest，common正式程序现已更新；此前需求申请批次“未覆盖common”仅说明当时边界。新Account.dll仅编四个客户端源文件、默认关闭存储，并同步common/LumaPlayer。10:30程序发布完成后，账户目录10:32起的并行修改属于后续业务迭代，本节23项结果对应发布快照，差异范围见NetWorkTest测试文档第一节。
同批AccountServerTest --instant真实独占MySQL13524执行23/23 PASS，0失败/取消；真实Luma和Cook通过本批Account服务转发注册、VIP0、退出/重登及伪造改密拒绝，Qt新双DLL链路通过。未跑180秒用例100、真实支付或外部提供商。配置和正式数据库未修改；新模块及符号身份统一见NetWorkTest测试文档第八节，证据src/temp/gateway-rebuild-20261017。

以下为此前需求申请补齐批次的独立记录：
2026-10-17 LumaPlayer/PdfReader复核修复及发布：Windows x64 Release/v120，独占本地MySQL 13617和每例随机新库；最终--instant实际执行23项，23通过、0失败、0未执行，运行合计27082毫秒。新增21至23直接从common发布版复测3/3；重复执行不增加唯一用例数。用例100真实180秒、长期压力、其他OS和真实厂商未执行。
本轮先补21/22，旧实现分别检出排队越序及短信持锁导致MySQL 1205；修复后全部通过。Account/AccountServer/AccountServerTest构建通过；普通/关闭产品渠道的真实双Wasm、TCP、测试网关、LumaPlayerServer与AccountServer往返通过，直接启动common/AccountServer.exe再次往返通过，所属进程退出0。正式INI、原厂libmysql.dll、原有符号包及正式数据库保持原样，未替换远端服务或产品试运行程序。
本轮最终报告：src/temp/AccountFollowup-20261017/reports/final/results.csv；基线reports/baseline/results.csv，发布版reports/published/results.csv，真实进程reports/network、network-policy和network-published各result.json。本轮未重编客户端Wasm，使用既有独立生产双模块及Node TCP宿主；GUI未执行。发布审核与旧程序备份见同目录release，正式符号包位于common/AccountServer。

上一批（本轮修复前）的记录：2026-10-17需求申请补齐最终批次：Windows x64 Release，独占本地MySQL 13517及每例随机新库；最终--instant实际执行20项瞬时，20通过、0失败、0取消、0未执行，压力执行0项；用例100真实180秒及其他长期压力未选。用例运行合计33095毫秒。此前开发期重复运行不增加唯一用例数。
Account/AccountServer/AccountServerTest私有构建通过，客户端默认无存储静态库与C ABI DLL构建通过，Account.cpp同源自测返回0，动态C接口创建/设置连接/销毁通过。实际TCP+独立生产双Wasm+测试网关+LumaPlayerServer+AccountServer验证注册、VIP0、退出/重登、伪造改密拒绝；关闭指定产品后QUERY_CHANNELS为0且创建订单被拒绝。实际AccountServer有序退出码0。
最终报告：src/temp/AccountRequests-20261017/reports/verified/results.csv；进程证据network-policy-verified/result.json；普通模式往返见同目录network/result.json；构建入口及CLI检查见entry-checks.json。测试网关为专门编译的NetWorkTestNode，不替换用户正在运行的正式网关。未运行GUI、本轮未重编Wasm、未测试Linux/macOS/Android/iOS、真实短信/微信/QQ厂商或真实支付。common正式程序未覆盖。

以下为2026-10-16历史批次：
2026-10-16独立模块及单实例批次：Account业务实现不含Qt或网络连接管理，独立Account.wasm与NetInterface.wasm实际构建通过；Account.cpp同源36项检查返回0，两个模块内存独立，网络模块无accountClient导出，Account模块无网络Link实现。
AccountServerTest --instant 15/15再次通过；原生NetWorkTest --all为75/75，网络完整33组全部通过（含后续Wasm/wx两组）；LumaPlayer真实Qt标题登录及新Account/NetSender桥接DLL通过；Cook独立双Wasm、原生TCP宿主7项及官方GUI2项共9项通过，GUI基础库3.17.4；该批语音关闭。
报告结果已整理到本文及common/NetWorkTest/测试文档.txt，不再依赖发布目录reports或临时文件。account-auth早期批次15项服务用例通过，但Account Wasm因工具链下载失败未编译；后续独立模块批次才完成双Wasm和诊断检查。两批限制分别记录，不把早期NOT_RUN改为通过。
短信/微信/QQ真实平台仍未配置。15项服务测试使用仅在AccountServerTest内编译的提供商夹具，不是生产万能验证码或官方平台上线证据。手机App界面、本轮目标OS编译及长期压力未执行。

二、预先确定的独立预期
新增25：动态ProtoMessage由同一字段协议编码/解码；STRING、INT32、UINT64保持原类型，未知可选字段兼容；错误类型、字符串内嵌NUL及损坏编码不能产生有效身份。客户端公开头与产物不得包含服务端API，服务进程不得以Account客户端库取得服务实现。
密码自注册账号保持唯一，PHONE为空及显示“未绑定”，不提示修改自设密码。手机/微信/QQ首次自动账号必须有不同随机用户名与不可公开的初始密码，按绑定情况返回提示。
改密必须经历用途3短信、独立验证、提交新密码。用途1/2验证码、错误/过期/已消费验证码、伪造/过期/跨产品或设备凭据均不能修改；五次错误后正确码也失效。
成功提交新密码后旧密码、全部产品/名额旧token失效，新密码可登录且清除提示，UID和手机号保留。事务取消不影响旧会话，凭据未被半消费。
客户端不得导出凭据；调用者伪造VERIFICATION被SDK覆盖；未验证/断线/取消后不能构造改密；旧响应和旧事件不能覆盖当前身份。
schema4升级保留旧UID、密码和会话，支持新增列后中断重启，重复启动schema5可用。所有测试均使用随机新库，不操作正式账号数据。

三、服务用例结果（原account.csv已归档为本节）
1 PASS：密码学固定向量、CSPRNG、MySQL标识/schema6/InnoDB/持久提交配置。
2 PASS：注册、重复账号、错误密码、跨产品权益及重启持久化。
3 PASS：按产品电脑/手机名额，App与微信替换，独立产品token及刷新/旧token退出。
4 PASS：演示180秒订单基本答题、幂等、换题、错误及期限；无复杂充值扩展。
5 PASS：真实数据库故障下履约事务回滚及重开。
6 PASS：两个真实MySQL连接并发履约，同单仅一次；这是短并发回归，不是长时间压力。
7 PASS：公开Account客户端和服务C ABI的注册、VIP查询、订单、刷新及迟到响应。
8 PASS：提交前取消注册回滚，取消回调不污染后续操作。
9 PASS：真实C编译单元调用公开API。
10 PASS：可信提供商命名空间、微信小程序/App Union共号、手机绑定/登录、自动账号与密码提示。
11 PASS：隔离夹具内旧Cook PBKDF2及FNV登录升级，保留UID。
12 PASS：未知手机不能改密；绑定码不能改密、改密码不能登录；错误验证码5次上限；不同设备/产品、伪造凭据、短密码拒绝；提交取消回滚；成功后凭据重放、旧密码及全部旧token拒绝；短信/凭据边界过期。
13 PASS：还原schema4差异后升级，原token/UID/密码保留；已新增列但未完成迁移的情况恢复；schema5重复启动。
14 PASS：公开SDK+服务API+真实MySQL完整发送改密短信、单独验证、设置新密码、重新登录，展示接口不泄漏凭据，初始密码提示清除。
15 PASS：未配置微信关闭；配置测试适配后微信、QQ、手机入口各自成功，第三方号码未绑定/需要改密，手机已绑定/需要改密；不同提供商不会误合并，未经验证授权拒绝。

四、Account库自测和实际转发
源码测试位于Account.cpp的ACCOUNT_SDK_TESTS代码及ACCOUNT_SDK_TEST_MAIN main，未建AccountTest工程。新增检查26至36覆盖初始未验证/UTF8未绑定文字、无凭据拒绝、事件不能当请求、凭据内存持有与展示脱敏、覆盖外部伪造凭据、取消及断线后清除。
原生构建使用Account原有vcxproj和临时属性，仅编译四个客户端源文件，关闭AccountEnableServer；无Qt、无数据库依赖。当时构建运行入口为旧的账号专用自测脚本（已由统一CMake选项替代）；当时sdk-selftest.txt记录成功，36项客户端检查及独立模块检查通过，结果已归入本文。
真实Luma链路使用Windows服务进程、TCP、网关及MySQL，新旧正常注册/登录/退出/VIP0均可用。对40018/40019绕过客户端保护发送假凭据，必须收到AccountServer的UNAUTHORIZED，不能因为业务进程拒绝命令或过滤参数变成INVALID。
真实Cook链路同样验证新命令与字段；另回归已有菜谱API、取消预检不清身份、断线后在线恢复及新手机替换旧会话，共7项通过。使用分别构建的生产NetInterface.wasm、Account.wasm与Node TCP宿主；Account业务测试与消息/网络代码不合并。
官方微信GUI验证登录/VIP0可见及安全页两项通过，页面无应用error，返回我的页面后仍为normal/VIP0；可复现入口见NetWorkTest测试文档第三节。未执行手机真机、Windows Server2012 R2、Linux/macOS/Android/iOS目标编译、长时间压力或用例100真实180秒等待。

五、复现和失败记录
构建：python src/CookServer/scripts/build_standalone_gateway.py --scope=account --output=<私有SDK目录>。
客户端：在现有原生工具链和匹配NetInterface/CorrespondParam SDK配置下，通过src/Account/scripts/CMakeLists.txt启用-DACCOUNT_BUILD_SELF_TEST=ON -DBUILD_SHARED_LIBS=OFF，编译并运行AccountSdkSelfTest。预编译SDK须像其他原生调用方一样提供匹配头、库及链接搜索路径；不把本轮验证fixture或历史temp SDK作为正式构建依赖。
服务：AccountServerTest.exe --instant --mysql-config=<本地隔离MySQL INI> --data=<预建独占目录> --report=<新CSV>。只跑新增用例用--cases=12,13,14,15。
Wasm：Account的Wasm诊断也用src/Account/scripts/CMakeLists.txt，传Emscripten工具链、-DDLLLIB=wasm -DBIT=32（或64）-DDEBUGRELEASE=release -DACCOUNT_BUILD_SELF_TEST=ON，编译目标Account，输出AccountProbe.js/.wasm。运行node src/NetGatewayTest/NetGatewayTest/run_wasm_test.js --module=<绝对NetInterfaceAPI.js路径> --account-module=<绝对AccountProbe.js路径>；执行Account.cpp同一套C++自测，检查独立内存与导出隔离。生产入口不启用该选项，只导出正式客户端接口。
本轮首次服务测试因未预建--data目录导致15项启动失败，未执行数据库用例；创建独占目录后重新测试通过。首次网络回归72/74，两个真实网关身份例因私有bin缺NetServerManager启动失败；补齐同一已发布网关后最终74/74。早期直接调用cl的工具环境失败，改为既有MSBuild工程编译后自测通过。这些失败未计为产品逻辑通过，也未覆盖原始失败报告。
数据库唯一账号反例预期输出MYSQL错误码1062，最终报告中该用例为PASS；不是本轮账号服务启动失败。
本轮MySQL使用13316及Cook专用13317、Redis16389，均为临时新实例。Cook测试宿主最后终止其独占数据库进程，不记作数据库优雅退出验证；正式3306、原Redis和CookServerRes未改。历史真实迁移的6个账号未重新导入、重置或赠送VIP。

六、发布与核对
AccountServer、AccountServerTest、CookServer、LumaPlayerServer、NetClientManager、NetServerManager和NetWorkTest在各自common目录；LumaPlayer只更新兼容C ABI的Account/NetSender DLL及所带NetClientManager，不覆盖业务AI的播放器EXE。CookWx在src/CookWx，独立两个Wasm和桥接JS完整同步，地址恢复175.24.198.162:5203。
静态依赖、匹配PDB、7z符号回读、文件哈希及非网关程序无CA签名私钥均由publish_gateway.py审核。原厂libmysql.dll、Cook HiRedis.dll与语音资源保留；不更改真实数据库、INI、identity或用户资源。最终身份见common/NetWorkTest/测试文档.txt（当前用例及第七节发布身份）。
本批首次AccountServerTest传入相对--data路径导致14例打不开隔离INI；改用文档约定的绝对路径后15/15通过。失败报告未覆盖为成功。正式3306及用户数据库未参与测试。

七、2026-10-17新增可复用用例与独立预期
16 高等级VIP续时与到期等级隔离（瞬时，PASS）：在独占真实库预置103的VIP3/到期2000和101的VIP4/到期3000；103正确答题后仍VIP3/到期2180，同单重试不重复增加，101仍VIP4/3000；原高级权益到期后演示只授VIP1/180秒，不复活高级套餐。
17 按产品演示渠道与执行者策略（瞬时，PASS）：关闭103后创建、换题、待完成答题返回CHANNEL_DISABLED，101仍成功；已履约订单关闭后可查且权益不撤销；全局关闭不能被产品覆盖。公开C API拒绝非法产品/布尔值，派生worker查询103关闭、101开启。
18 服务池共享来源与总认证限额（瞬时，PASS）：在owner及worker交替提交认证；同根第6次拒绝，不同根合计第61次拒绝；关闭owner后worker仍可查询渠道，不依赖owner对象存活。
19 独立慢请求隔离与同来源保序（瞬时，PASS）：实际生产AccountDatabaseTask双执行者，测试提供商用Semaphore保持阻塞；另一根的真实已注册账号查询先完成且可信产品覆盖正文伪造值，同根查询没有越过慢请求；释放后同根按序完成。预取消合法注册后检查真实数据库无该用户，夹具停止并回收全部所属线程。
20 有限入口任务与原总期限（瞬时，PASS）：实际CTaskThreadManager投递AccountFrameTask；验证原接收1000+剩余100=1100、服务代次保留、正文正确提取；40017事件不能作请求，合法取消控制被接受。
运行入口仍为AccountServerTest --instant或--cases=16,17,18,19,20，--data预建且使用绝对路径，--mysql-config指向独占测试实例，--report使用新CSV。
额外验证不计作上述20个用例：默认纯客户端静态库、C ABI DLL和Account.cpp自测；before的客户端/服务模式及字面依赖提取；7种非法CLI；真实普通模式和关闭渠道的进程往返。DLL未带服务入口，编译只含四个客户端源文件，无MySQL/Cini存储源码。
上一批已知限制（本轮已修复其慢步骤持锁及排队越序）：当时预留查询执行者不消除数据库行锁，改密/自动开户KDF和短信发送仍可能持锁等待。多机吞吐、长压、其他OS、目标手机实机与真实外部渠道均未执行。共用提供商context仍顺序调用，不要求原适配突然变为并发安全。
设施失败记录：最初独占MySQL启动脚本在Python3.6缺CREATE_NO_WINDOW常量时退出，尚未执行数据库测试；改为对应Windows标志后正常启动。独立测试实例优雅shutdown，正式3306未接触。唯一账号反例1062是预期数据库错误，所属用例通过。

八、2026-10-17复核回归、失败与最终发布
预先独立预期：本轮编辑前记录于src/temp/AccountFollowup-20261017/test-plan.txt；沿用原1至20预期，21/22先在旧生产代码上执行并记录失败后再修复。
21 排队同根写入与保留查询FIFO（PASS）：实际双worker，A阻塞普通worker，B答题再查状态，C独立查询；释放A前C成功，B不能插队，释放后答题先完成、B状态为真实VIP1。旧实现FAIL，已有用例19不覆盖该情况。
22 短信发送阻塞与真实跨产品查询（PASS）：闸门位于实际sendSms提供商回调；回调未释放时另一账号103的实际QUERY_STATE已成功，而非只查询无数据库渠道。旧实现FAIL并输出1205，修复后通过。
23 短信发送取消期限停止及预留限流（PASS）：发送回调阻塞中直接查库确认used=2且验证码不能验证；分别取消、使原期限到期、停止服务并join、返回发送失败，均保留不可用预留与发送额度，重发在提供商前返回BUSY且没有创建用户；成功对照可激活并验证消费。用例不声称能回滚外部短信或强制中断任意提供商。
全部23/23包括原12/14的改密、跨产品/设备、取消、全部会话撤销、重放、过期和SDK流程，以及原10/15自动开户/提供商关联；没有把短回归标为长期压力。新增用例入口：AccountServerTest.exe --cases=21,22,23 --mysql-config=<隔离本地INI绝对路径> --data=<预建独占目录绝对路径> --report=<新CSV>；--instant已包含1至23。
开发期失败保留：初写回归误用AccountWire不可复制/无clear接口导致测试编译失败，改为输出参数和既有消息接口；随后对新增单行if的排版脚本误切嵌套调用，编译检出后修正。最终源码重新构建、全量23项及common直接复测通过。Node宿主启动时有VS Code crashpad访问拒绝日志，但进程退出0且应用断言、子进程退出均通过，该日志未当作服务故障忽略。
发布使用未修改的src/CookServer/scripts/publish_gateway.py，仅用本轮临时适配器兼容本机Python3.6的Path/字符串/subprocess参数；先audit-only通过，再--products AccountServer --publish。审核x64 PE导入仅系统库、EXE与PDB身份匹配、非网关无CA私钥、原厂MySQL DLL哈希、7z归档测试及解压回读哈希；旧服务和测试程序备份在release/previous/AccountServer，配置不复制。发布后程序哈希与已测构建逐字节一致。
AccountServer.exe SHA256=CD0C472793A7BF5D170DF32BFFF31885908DBD3D5326CE15582B36325C446B48
AccountServerTest.exe SHA256=95760FB997FB2E860BA45FF825BA2C1E30DA1252EF43372B10D66D1CC54CA184
libmysql.dll SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
common/AccountServer/symbols-AccountServer-20261017-account-fifo-isolation.7z SHA256=8FD788E14A0181A3D42142C24E85E5B9E9B6DEEB08869200B2FDC358C8D2130B
发布清单：src/temp/AccountFollowup-20261017/release/release.json。原20261016符号包保留。独占MySQL通过mysqladmin shutdown正常回收；正式3306和账号数据未接触。

九、连接恢复独立预期及受控验收（2026-10-17）
预期在开发前记录于src/temp/AccountRecovery-20261017/test-plan.txt。新增24先在旧生产实现执行，真实wait_timeout过期后登录返回存储失败，基线保留于reports/baseline/results.csv。最终24/24包含旧的幂等、改密撤销、取消、同根排队FIFO、短信锁隔离等预期，重跑不叠加唯一用例数。
24 四个公开服务句柄在各自连接建立时继承wait_timeout=1，立即恢复独占实例原默认值，再有意等待真实超时；依次公开C API密码登录、原UID/VIP比对及实际QUERY_STATE，全部通过，最终库只有原一个用户。此测试要求隔离MySQL有全局设置权限，禁止对正式实例运行。
可复用进程入口：src/NetGatewayTest/NetGatewayTest/account_recovery_process_test.js，参数--gateway=<NetWorkTestNode.exe> --account=<AccountServer.exe> --service=<SplitViewerServer.exe> --module=<生产NetInterface.js> --account-module=<生产Account.js> --mysql-config=<独占回环INI> --mysql-client=<mysql.exe> --output=<新目录>。每次随机新库，传输代理仅回环，不输出包/SQL/秘密；最终从common启动两项服务。
12项实际断言：102有效VIP3保级精确+180秒、同单幂等且101/103不变；到期VIP5续期为VIP1；履约写事务中真实断开回滚无部分权益；测试代理返回受控1205后在ROLLBACK执行时真实断开且后续恢复；服务端COMMIT成功后代理丢弃应答，原请求失败、数据库确实只履约一次、调用方显式同单重试不再加时；事务前断连后恢复；持续不可用有限失败及退避后同进程恢复；元表暂时移走时恢复拒绝且没有补建，恢复表后原用户可继续；恢复中取消不注册；原250毫秒期限到期不注册；最终退出重登；恢复握手受控等待中停止服务并回收worker且不注册。未执行物理mysqld重启，实际断连为申请允许的替代路径。
开发期故障保留：首次进程夹具未处理题目尾部“ = ?”和mysql.exe的CRLF，修正后进入故障场景；故障测试发现仅补重连还会在COMMIT应答丢失时误报成功，因此改为检查事务SQL回执。之后两个夹具步骤未等待连接退避结束，改用已履约订单的幂等核实确认普通worker就绪。一次重链时测试进程尚占用EXE导致LNK1104，待所属进程结束后重链成功。最终源码和当前公共SDK重新全量验证，失败报告没有改写为成功。
最终CookWx 8项：普通注册VIP0、原菜谱API、密码登录保持UID、明确状态查询/退出/重登、新改密字段及伪造凭据拒绝、取消媒体预检不清身份、前台恢复在线核验、新手机替换旧会话。复用src/CookWxTest/scripts/gateway_v3_smoke.js，临时包装器只选最终common账号服务并插入明确退出/重登，不修改Cook产品源码。该隔离Cook实例的MySQL13638和Redis16437由既有夹具结束时终止，不记作数据库优雅退出；账号专用MySQL13637另由mysqladmin正常关闭，正式3306未参与。
发布仅账号闭包，公共网络SDK来源及库哈希保存在network-dependencies.json；官方publish_gateway.py检查x64系统导入、原厂DLL、匹配PDB、签名私钥不泄漏、7z测试及解压回读。当前发布身份：
AccountServer.exe SHA256=9281F939A7119A1C7D249E434B9C34515DCB652E53A64F97416FA3532F8A3244
AccountServerTest.exe SHA256=BEF1379436C48EDB8B857B229A01380CDF01217472BC17A26CC140D6C1AE77D7
libmysql.dll SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
common/AccountServer/symbols-AccountServer-20261017-account-recovery-current-sdk.7z SHA256=BB5399446BF539FC08C55C39B6430B6439EC196F2C23F9391F6808044B69C658
完整清单src/temp/AccountRecovery-20261017/release-current-sdk/release.json；正式INI哈希与本轮发布前一致。远端175.24.198.162未部署，现场账号未重新登录；需部署这份新程序后再核实线上恢复。

十、LumaPlayer/PdfReader现有申请与发布版复核（2026-10-17）
两份申请磁盘版本仍保留已修复问题的原始描述和首次发布记录。本轮复核源码、上一批最终发布身份，并直接执行common测试程序；没有发现新的非支付条目，没有重复实现或生成新的不同二进制。
选择12、14、16、17、21、22、23，实际7/7 PASS、0失败/未执行，合计9319毫秒；使用独占MySQL13647及随机新库，报告src/temp/AccountLumaPdfReview-20261017/reports/results.csv。该批是针对现有申请的再次验收，完整24项、产品102实际网络与CookWx8项仍归前批，不累计唯一用例数。
通过条件包括同根排队顺序、不同根真实查询进展、短信回调阻塞期间103数据库查询，以及取消/期限/停止/限流、改密撤销、高等级和产品策略。短信采用测试适配，不声称真实厂商已配置；GUI、远端与支付未执行。
当前common服务SHA256=9281F939A7119A1C7D249E434B9C34515DCB652E53A64F97416FA3532F8A3244，测试程序SHA256=BEF1379436C48EDB8B857B229A01380CDF01217472BC17A26CC140D6C1AE77D7，二者与上节当前发布及已验证私有产物完全一致；EXE/PDB匹配、x64系统依赖、原厂MySQL DLL及签名私钥边界再次经官方发布工具审核，见本轮release-verification/release.json。沿用匹配符号common/AccountServer/symbols-AccountServer-20261017-account-recovery-current-sdk.7z，保留现有common程序，没有把仅临时构建写成已发布。
两份申请已明确区分历史问题和当前解决状态，LumaPlayer重复状态标题已修正，最新部署说明指向当前版本。正式INI、用户数据和其他产品不改；本例独占MySQL正常shutdown。

十一、2026-10-21新增瞬时用例与交付范围
26 PASS：100/101/102/103同UID、独立device同时有效；101/103各自电脑/手机名额；101电脑换机及刷新不撤其他产品/手机，跨产品token拒绝，同库第二数据库实例/新合法endpoint用原凭据恢复。缺陷基线先失败后修复。
27 PASS：真实旧schema5共享父槽升级schema6，以及仅加列、已换主键/去索引、已复制产品槽、已移除旧槽等待最终FK/版本四种中断恢复；两产品旧token、UID/密码、设备/代次/期限、VIP、已履约订单不丢；重复启动、11张InnoDB表/外键与跨产品拒绝通过。未知旧FK拒绝且不删token/父槽、不提前提升版本；该负向检查旧实现先FAIL，修复后通过。
最低联调T01-T09的当前证据及范围变更见本文件第十六节；本节保留2026-10-21当时的结果，原A07/T07当时未完成/未运行，现按用户决定取消。跨节点T09及多账号进程的未测边界仍保留，不能把原生27项和网络15项累加为端到端全通过。旧发布与旧schema5结论保持其历史时间范围，不能作为schema6已发布/正式库已升级证明。


2026-10-23 选定NetSender的同一Account核心追加验证计划（执行前登记）
7号既有公开SDK用例补充借用发送表契约：未绑定/未连接拒绝，错误版本/大小拒绝，预留到post之前登记，完整uint64原号，待请求/提交内不可换绑或重入，编码失败、登记拒绝和post拒绝都只取消本次原号且不重放，post返回前响应也能结算。这部分用受控发送器检查库边界，不当作真实网络或性能通过。
101/102/114三提供方以及103四业务使用Account主动request入口；两ABI的独立Account/NetPeer使用调用方同一JS NetSender实例跑15项真实网络回归。最终核心变更后重跑1-27,100-114完整正式批次，含180秒VIP和600秒稳定性，沿用原已登记阈值。

十三、统一NetSender候选验证记录（2026-10-23，以下保留执行时记录，最终见第十四节）
新增预期已在本节前的执行前计划登记。7号公开SDK用例补充受控发送器契约：错表版本、未连接/未绑定、精确高位编号、提交重入/换绑拒绝、prepared先于post、拒绝post/坏参数/登记拒绝各取消一次且不重放、begin失败不发、post返回前到达的响应可结算。该受控部分不计真实网络覆盖。
unified-native-smoke：7、9、101、102、104、105、114共7项实际通过；含纯C、原生NetWork、桌面IPC、Peer及异常/发送责任场景。所有自有MySQL正常退出0。
unified-20261023：两ABI NetPeer dll only与Account dll only实际编译通过，未链接Peer静态闭包进Account。使用include/NetSender/NetSenderAPI.js入口，两ABI各56项独立堆消息/发送契约检查通过，含0xfedcba9876543210精确原号、post拒绝、坏正文和prepared拒绝不交付；首次桥测试保留了前段未取消等待，换绑被正确拒绝，修正测试先结算原等待后重跑通过，未修改产品去放宽换绑。
unified-wasm32-retry、unified-wasm64-retry各15/15真实网络通过：同UID产品/设备隔离、会话替换/刷新/退出、越产品授权拒绝、VIP幂等、SQL事务前后故障/不明提交、断连退避恢复、缺元表拒绝、取消/原期限/恢复中停止。测试将当前src/CookWx调用者接线及本次AccountProtocol.js组装到自己的输出目录；首次直接从源码require因生成常量不在src而失败，故障批次保留，不把该设施失败算作业务测试。
三种原生提供方分别实编Account DLL及同源C++/纯C消费者通过；dumpbin实际导入只对应所选NetSender、NetWork或NetPeer，C++单例重复取得一致。首次NetWork变体发现VS包含目录优先级错误，已将独占SDK配置移到现有配置组之后，重跑三种全部通过。该检查是Windows x64 ABI/消费者验证，不冒称手机设备网络实测。
完整正式unified-native-final正在执行，选1-27,100-114，35瞬时/7压力；原阈值不变：有效query RPS下限6×min(clients,8)，P95≤500ms、P99≤1000ms，非预期错误0；正式600秒混合及180秒VIP。111为32轮生命周期，服务及发生器资源、账目和SQL分别报告。发布前填写最终42项结果及对应资源/吞吐数据。
证据根：〈本流程临时记录，已清理〉；src/temp/Account/wasm{32,64}/dll/release/unified-20261023；〈本流程临时记录，已清理〉。
Linux、原生32位、Android/iOS、微信真机和微信官方上传未执行；不声称全平台或全天候保证。

十四、最终正式结果与实际交付（2026-10-23）
unified-native-final完整42/42 PASS：35瞬时、7压力，失败/取消/未执行均0。稳定编号1-27、100-114全部执行；100真实180秒VIP到期、110真实600秒混合窗口、111真实32轮连接/关闭，112真实独立账号服务重启恢复均通过。使用同批已修正IPC的独占网关/业务夹具；不能由本结果推出其他common旧生产网关已修复。自有MySQL/Redis退出0，没有改变正式配置、数据库或运行进程。
106：1/4/8/16客户端各30秒，窗口有效RPS=7.933/40.633/60.867/133.800；P99=141/124/157/215毫秒。107四产品90秒混合共11926个实际请求、最终11926成功；窗口内11910成功，有效RPS=132.333，分接口最大P99=217毫秒。110四产品600秒混合共80294请求、最终80294成功；窗口内80278成功，有效RPS=133.797，分接口最大P99=217毫秒，非预期失败/超时/取消/未结算均0。16条分产品/操作账目及独立SQL订单/履约判定全部通过。
110每秒采样各600行：AccountServer私有内存7,364,608至8,347,648字节，句柄362至364，线程15至18；发生器私有内存19,869,696至20,914,176字节，句柄374至375，线程28至30。预热后的增长边界、有界停止和四产品进展由正式用例实际检查通过，不将本机600秒结果扩写成无限并发或全天候承诺。
原生三提供方各自Account DLL与同源C/C++消费者全部通过，实际导入与所选NetSender/NetWork/NetPeer对应。原生CloudRebuild正式源码编译通过（工程实际为Win32），独占原生入口发布器5项通过：两种转发、桌面恢复、缺提供方保留旧入口、目标被占用时原子替换失败且旧入口不变。
两原生CMake入口实际配置/编译/链接通过；Account Wasm32、Memory64的CMake路径各实际编译并发布至私有SDK通过，与Python直接编译所得Wasm摘要完全一致。新Account.a两ABI实际归档、最终静态链接真实NI并运行均0。三种rebuild原生正文与本轮修改前备份一致。tools/wasm未创建或恢复。
Wasm接口候选各56/56、真实网络各15/15；发布后增加统一入口与原入口返回同一模块工厂的独立检查，实际公共SDK各57/57通过。SDK错位数、错配置、入口摘要篡改拒绝及错误写入后的原子回滚4项通过；第一次临时测试未指定dll校验模式而错误选中已有静态记录，修正测试上下文后验证真实dll事务，原失败材料保留。
common/AccountServer实际发布文件再以独占环境跑101、102、103、114，4/4 PASS，含真实C/C++收发、四业务及Peer；自有MySQL/Redis退出0。公共原生SDK消费者从实际lib/Account.dll加载，C/C++创建/状态及新request拒绝路径通过。两公共Wasm入口各57项通过。CookWx使用公共SDK组装到src/temp/CookWx/unified-account-20261023，扁平network/NetSenderAPI.js与NetPeerAPI.js的模块工厂严格相同；没有覆盖common/CookWx或上传微信。
交付清单及所有摘要：〈本流程临时记录，已清理〉。Server/Test/MysqlCpp及Account DLL与PDB身份匹配，两个新tar.xz符号包解包回读一致。发布前文件保存在各publication/previous。Wasm32为根include/lib，Memory64为原lib/Wasm64SDK；没有覆盖原生32位。
NetPeer.wasm两ABI未写入且摘要保持原发布版，NetPeerAPI.js的生成加载代码正文完全相同，只增加真实本轮生成的统一入口记录。没有更新公共NetSender/NetWork/ProcessWork等原生网络DLL或其他业务生产程序，没有交付test-fixtures；网关维护AI须审查通用源码及决定配套发布。

十五、重新编译与账号范围发布复核（2026-10-23，计划及实际结果）
用户明确要求复核Account是否还需修改，若无必要改动则重编全部账号相关内容并发布。当前未发现需要改变Account核心契约的新增问题；调用者受保护业务包装的旧builder/submitter缺口仍按接入交接处理，不纳入账号库已经修复的声明。
本批标识rebuild-release-20261023-2，独占源码/发布前摘要记录在〈本流程临时记录，已清理〉。原生x64 Release完整重编依赖、Account静态库、AccountServer/Test及真实业务/网关测试夹具；另外重编三提供方Account DLL并运行同源C/C++消费者、核对实际导入。两ABI先重编Peer配套依赖，再编独立Account only；Account交付须与实际公共Peer配对，不扩大网关发布范围。
本批复用既有稳定编号1至27、100至114，完整42项，35瞬时/7压力；100真实180秒，106为1/4/8/16各30秒，107四产品90秒，110真实600秒，111为32轮。阈值保持有效query RPS下限6×min(clients,8)、P95≤500ms、P99≤1000ms、非预期错误0；实际SQL/终态/资源和有界停止判定不变。另跑两ABI各57项绑定及15项真实网络，独立记录模块与源码摘要，不沿用旧报告冒充本批执行。
发布仅更新common/AccountServer的x64服务/Test、必要依赖/许可和匹配tar.xz符号，配套原生Account公共SDK及两ABI Account Wasm。网关生产程序、其他业务交付及CloudRebuild正式工具不发布；正式INI、数据库、identity及现有正式进程不改。发布前审查导入、PDB身份、SDK配对和实际依赖摘要；发布后从common及公共SDK重新做最小消费者/真实客户端检查。源码或依赖在构建后发生变化时先重新核对，不把变化前产物当成最新源码。
状态：本批重新编译、正式测试、实际发布及发布后复核完成；第十四节保留上一批实际结果。
实际结果：全新原生依赖、Account静态库、AccountServer/Test和私有网关/四业务夹具全部编译成功；三提供方Account DLL/C/C++消费者分别运行0，真实导入及DLL/PDB匹配。714份相关源文件/工程摘要与批次开始一致，Account核心没有追加实现变更。
完整42/42 PASS，35瞬时/7压力，失败/取消/未执行均0；100实际180秒、110实际600秒、111实际32轮，原预定阈值未放宽。106的1/4/8/16客户端有效RPS依次为8.033/40.733/60.867/131.333，P99为140/123/169/215毫秒。
107四产品90秒混合：实际请求11908，最终成功11908，窗口成功11892，有效RPS=132.133，分组最大P99=263毫秒。110四产品600秒：实际请求80739，最终成功80739，窗口成功80723，有效RPS=134.538，分组最大P99=217毫秒；实际SQL、终态和有界停止判定通过。
110资源：account_server采样600次，私有内存[7368704, 8749056]字节，句柄[360, 362]，线程[15, 18]；load_generator采样600次，私有内存[19501056, 21344256]字节，句柄[376, 377]，线程[28, 30]。
两ABI独立Account各57/57、真实TCP/账号服务各15/15通过；Account.a两ABI重新编译、真实NI最终链接并运行0。Peer及其静态依赖已私有重编，所得Peer.wasm与公共摘要不同；本轮不发布新Peer，Account交付和网络测试均使用匹配的现公共Peer。
发布后以common/AccountServer实际程序再跑101/102/103/114，4/4通过；公共Account.dll消费者核对实际加载位置及C/C++状态/请求入口通过，两公共Wasm模块各57/57。所有所属MySQL/Redis正常退出0，发布清单逐文件哈希回读及符号归档回读通过。
证据根：〈本流程临时记录，已清理〉；原生完整报告〈本流程临时记录，已清理〉；两ABI账号模块为src/temp/Account/wasm{32,64}/dll/release/rebuild-release-20261023-2，静态组合在对应lib/release目录；网络报告为〈本流程临时记录，已清理〉。最终清单为common-publication/release.json、native-sdk-publication/manifest.json、wasm-publication/manifest.json及当时的临时身份/审核记录（已清理；当前发布身份见第二十二、二十三节）。
本批只更新账号程序及SDK，没有发布网关生产程序、其他业务、CloudRebuild或小程序交付，没有修改正式INI/数据库。原A07/T07在该批未实施/运行，现已按用户决定取消，见第十六节；跨节点T09、Android/iOS/微信真机及Linux未验收。库及账号链路通过不证明调用者受保护业务包装或新媒体租约方案已接齐。

十六、网关协同T01至T09验收索引与剩余项（2026-10-23当前状态）
确认：原A07/T07已取消。用户已批准本机账号补验；当前可用环境已完成，新增六项和失败修复见第十七/十八节。前文各批次历史结果按对应环境和产物读取，不累计成一次端到端全通过。
T01/T02：同UID四产品并存、权益/会话和设备类别隔离已有真实证据；115/116/118/120追加状态变化后的对照核验。手机/微信类别在Windows宿主模拟，不算目标真机。
T03：115禁用后登录、查询、VIP和刷新拒绝，提交退出后恢复enabled不复活旧token；117刷新30秒；118四组/四轮真实刷新、退出、新设备登录竞争；119两类旧会话到达顺序。均通过。SQL夹具不是正式通知触发，没有新增管理员后台或可靠广播。
T04/T05：伪产品/来源/跨产品token、过期/旧设备/代次拒绝及产品独立VIP、真实180秒、订单幂等和渠道策略见前批。真实第三方支付未验收，本批不重测180秒或600秒。
T06：既有服务重启、数据库故障/退避恢复、提交回执未知、不重放、原期限/取消/停止证据保留；本批112和两ABI各15真实网络再次通过。物理数据库/集群故障不在已测范围。
T07：已取消，不记通过或待执行；替代有限播放地址由业务实现并验收。账号只给方案，不改Cook代码，不能以取消T07宣称媒体接线已通过。
T08：116真实双AccountServer独立进程共享隔离MySQL，跨进程核验刷新/退出/新登录及旧实例重启、产品/设备隔离通过；既有schema升级与数据保留证据另见27和前批。通知传播与数据库核验分开，不宣称即时跨节点广播。
T09：真实跨机器NOT_RUN。120完成本机整组正常退出后，同一Account保留凭据并由应用显式换回环入口；撤销不复活、另一产品存活、返回组见最新权威及SQL计数通过。它不验证自动发现、物理节点失联、断网时延或数据库HA。
数据库HA与平台：没有集群/异机/手机/微信/Linux环境，用户确认本轮仅本机实测和代码检查；源码检查及CSystem非Windows测试宿主限制见开发文档第十六节。真实厂商/正式服务器部署亦未做。不把缺环境项伪造通过，也不把通用依赖限制转成越界代码改动。

十七、账号侧补验实施计划（2026-10-23，执行前登记）
确认：用户已要求开始账号侧补验和必要修复，并要求更新需求/开发/测试及新增使用说明。原A07保持取消；Cook仅保留方案，网关源码/协议/构建脚本/公共程序不修改。以下编号追加在114之后，不改变既有42项的身份或历史结果。
115 瞬时：真实Account客户端访问两个产品，隔离库夹具将目标账号enabled置0后，已准备的查询、VIP、刷新及新密码登录均应由真实AccountServer拒绝；另一个账号保持正常。禁用期间用旧会话完成正式退出，再恢复enabled，已退出token仍拒绝，新登录可恢复原UID。SQL仅用于一次性测试库故障/状态准备，不要求SQL变更自动发服务通知，不新增管理接口。
116 瞬时：两个独立AccountServer进程、各自隔离网关/真实业务进程连接同一个随机MySQL库，确保每条路径只有其对应账号进程可处理请求。验证跨进程刷新旧token失效、退出提交后另一进程拒绝、旧token迟到退出不撤新会话、同产品另一设备类别及另产品保持、旧账号实例重启后仍按持久权威判定。不以同机双节点冒充跨机器HA。
117 压力：16个独立Account客户端持续刷新各自会话，正式固定30秒（开发可记录缩小值），保留生产认证限额；全部已接纳请求唯一终态、实际业务成功，窗口结束完整结算，旧token不复活。记录有效成功RPS、全部终态P50/P95/P99/最大值、逐秒服务/发生器资源；沿用既有P95<=500ms、P99<=1000ms及预热后内存增长<=64MiB、句柄<=32、线程<=4的预算，刷新吞吐先如实测量，不虚构旧查询接口的吞吐等价性。
118 压力：4组同账号旧设备刷新/退出/新设备登录形成最多12个同时在途的会话变更，正式4轮、开发2轮；每组旧设备两实例先取得真实签发token（同槽后登录会使前一个失效），预留旧查询后交错提交三类请求。原始服务端响应中的刷新允许OK或UNAUTHORIZED，旧退出幂等，登录必须成功；每轮收敛后新设备在线核验成功、旧token查询失败，迟到旧结果不恢复SDK身份。另一个产品和同产品手机类别为对照。认证总量和单根次数均不超过现有每分钟60/5限制，不以放宽生产限额制造压力通过。请求账目和逐轮结果落盘，无秘密正文。
开发批次：先构建x64 Release账号服务/Test，运行115/116和117/118的小规模同源入口；失败保留原批次证据，修复后重跑相关场景。正式批次选择115-118及受影响的7/9/26/101/102/104/105/112/114，必要旧压力按实际变更风险增加，不默认重跑所有600秒或180秒用例。
环境：沿用已有匹配静态SDK的独占副本和已编译网关/业务测试夹具，只启动本轮拥有的回环进程、新非3306 MySQL及随机库；不修改网关/Cook代码，不操作生产数据。构建、源码差异、所有进程身份/正常退出、实际报告和失败材料归〈本流程临时记录，已清理〉。
范围：真实多机、数据库HA和Android/iOS/微信/Linux实机缺少环境时保留未执行，并在使用说明给出正式准备条件；不安装工具、创建生产集群或将本机模拟记为实机通过。此处保留执行前计划；最终结果见第十八节。
开发期新增定位与119独立预期：首批115夹具误用MysqlCpp的1基参数下标，改为既有0基后115通过；初版116错误假定同设备多个token并存，真实契约每用户/产品/类别仅一个有效token，后登录替换旧token。改用同一真实Account对象关闭/重建网络后访问第二账号进程，再回第一进程核验，既不注入SDK凭据也不修改生产契约。
118第0轮通过、第1轮新登录随后核验失败，怀疑旧会话通知与已提交的新登录交错。先追加119瞬时用例：用真实服务核心/随机MySQL取得旧会话及新登录响应，受控安排旧会话通知先于新登录响应交给公开Account接口；新登录必须可结算，旧查询响应及重复旧通知不能恢复/清除新身份。该受控顺序测试只证明SDK状态机，不代替118真实网络。先以当前未修客户端静态SDK执行119保留失败基线，确认后只修Account核心，再重编并回归。
120瞬时独立预期（实现/执行前登记）：用户确认只用C盘现有MySQL/Redis和本机127.0.0.1多进程环境，无Linux/手机/远端节点。新增本机整组退出测试：两套独立网关/账号/真实业务路径共享随机MySQL；先确认合法账号及另一产品会话，正常结束第一组拥有的账号/业务/测试网关进程，保留原Account对象的凭据显式接入第二回环路径，必须在线核验同UID且用户/会话计数不因恢复重复新增。第二组退出该产品后其旧状态不得因重连复活，另一产品保持；重建返回路径仍看到正确持久状态。此项是同机、应用显式切换入口，不声称测试自动跨机发现或物理断网/数据库HA。源码检查另记录无环境平台的边界，网关/Cook源码不修改。
119追加独立顺序预期（发布前复查、执行前登记）：除旧通知外，旧查询的UNAUTHORIZED也可能先于已提交的新登录响应到达。先由真实服务撤销旧会话，再返回旧查询拒绝，最后返回独立密码登录的真实成功；旧身份须立即清除，新登录仍须结算并可在线查询。先在当前仅修通知的客户端保留失败基线，再决定是否修同一核心失效分支；不改变网络协议或生产限流。

十八、账号侧补验最终结果及发布（2026-10-23）
1. 身份与范围。
批次session-verification-20261023，修复后的完整指定回归候选为session-verification-20261023-final；最终公共SDK配对候选为session-verification-20261023-paired。只改AccountClientState.cpp及AccountServerTest源/工程文件，共13份既有文件和2份新增文件；AccountServer业务、网关源码/协议/构建、调用方业务不改。原生正式压力使用已固定的匹配SDK/私有宿主。收尾期间其他工作流发布新公共网络/业务程序，首次保护摘要检查实际失败且保留记录；重新读取网络规范4.24并核验新SDK身份后，只重编Account三提供方和两ABI，不回滚或自行发布对方程序。Account核心源在最终回归及配对构建之间一致。
程序现登记48项（39瞬时/9压力），1至27、100至120。下文正式批次只执行选定16项，不声称48项全部重跑；前一批42/42、180秒及600秒保持原身份和真实范围。

2. 失败基线与修复。
最早开发115失败是测试MysqlCpp参数错误使用1基下标，改回既有0基；116最初假定同设备多token共存，按实际每账号/产品/类别仅一有效token改用真实断连重建，同一Account保留凭据。没有为夹具改变生产会话契约。
118真实网络出现新登录随后无身份；119原静态SDK实际FAIL：old session event swallowed the already submitted new login。两旧公共Wasm模块同样复现新登录不再pending。仅修事件的候选先通过该场景。
发布前119追加旧查询UNAUTHORIZED先于新登录响应；仅修事件的版本实际FAIL：old unauthorized response cancelled the already submitted new login。两ABI中间候选受控检查同样观测CANCELLED。两分支改用共用保留独立认证逻辑后，最终原生119及两ABI11项状态检查通过。失败批次/原始报告全部保留，不把修复前失败改写成功；受控消息不冒充网络服务授权。

3. 最终原生正式执行。
session-formal-final-20261023：7、9、26、101至105、112、114至120，16/16 PASS，14瞬时/2压力，失败/取消/未执行均0。使用C盘现有MySQL/Redis程序启动独占非3306实例和新随机库，127.0.0.1实际进程；拥有的MySQL/Redis均正常退出0。所有期限和生产认证/容量预算保持，无正式数据/INI改动。
115实际禁用拒绝、退出后重新启用账号的状态隔离；116双真实账号进程的提交可见性及旧实例恢复；118正式4轮、4组、12个同时在途会话变更，共48次竞争变更，另产品/手机类别对照及SQL计数通过；119两种迟到顺序通过；120整组正常结束及显式切换、返回路径通过。程序日志、实际网关/业务/账号PID及SQL判定在报告对应随机夹具目录。
117为16客户端、真实刷新40004固定30000ms：发起4011、结算4011、成功4011，窗口内成功3995，有效RPS=133.167；P50/P95/P99/最大=109/171/201/248毫秒，在途峰值16，忙/业务拒绝/失败/超时/取消/未结算均0。吞吐按窗口内成功计算，延迟包含最终结算，未将查询阈值冒用为刷新吞吐标准。
117资源逐秒曲线：account_server采样31次，私有内存字节[7221248,7917568]、句柄[363,364]、线程[17,18]；load_generator采样31次，私有内存字节[18034688,18345984]、句柄[372,374]、线程[27,29]。原P95<=500ms/P99<=1000ms及增长预算通过，不宣称无限负载或全天候无泄漏。

4. 三原生提供方和两Wasm ABI。
NetSender/NetWork/NetPeer分别重新编译Account DLL并运行同源纯C/C++消费者，全部退出0，实际导入只对应所选提供方，DLL/PDB身份匹配。它们是Windows x64消费者验证，不代替手机实机。
两ABI独立Account dll only实际重编，各57/57桥接、11/11受控状态检查，以及各15/15真实TCP/账号服务通过。最终paired再次使用网关维护方新公共Peer完整配对；Peer/Interface生成物由对方工作流更新，本任务没有写入这些文件。配对阶段NetPeer.wasm、NetPeerAPI.js和统一NetSenderAPI.js的候选/公共字节相同。Account独立模块未静态复制第二套Peer运行时。Node结果不是微信/移动端验收。

5. 实际发布与发布后核验。
更新根lib/Account.dll、Account.lib导入库、Account.pdb；Wasm32根include/lib及Memory64 lib/Wasm64SDK中的AccountAPI.js/Account.wasm；common/AccountServer/AccountServerTest.exe。接口头/协议常量字节未改；AccountServer生产EXE及其MysqlCpp/libmysql/正式INI保留现有字节。匹配新增symbols-AccountClient-20261023-session-fix.tar.xz、symbols-AccountServerTest-20261023-session-verification.tar.xz，归档回读与对应PDB一致。
发布前逐文件备份、依赖摘要/导入/符号身份检查，发布后回读与候选一致；新SDK配对发布前重新固定保护清单1121份可读公共网络/业务/服务配置，配对发布及复测后保持该阶段摘要。首次清单与其他工作流更新差异另存concurrent-public-observations.json，不将“本任务没写网络”说成共享仓库网络始终没变化。若干不可读业务文件只记录，不改权限或触碰。既有AccountServer搭配实际common新Test再次执行115/119/120通过；公共Account.dll同源C/C++消费者及两公共Wasm57项/11项均通过。本任务未部署远端、发布正式CloudRebuild或网络/其他业务程序。
完整清单和校验见〈本流程临时记录，已清理〉；原始输入保护清单、源码/失败材料、gateway-review-original.txt及各编译命令和日志也在该目录。原生正式报告〈本流程临时记录，已清理〉，最终发布后session-common-paired-20261023；最终两ABI真实网络session-wasm{32,64}-paired-20261023。使用说明文档.txt给出当前部署和测试入口。

十九、文档及符号整理验证（2026-10-26）

确认：用户要求删除已核对的网关协同申请，并只保留最新符号。业务建议移入现有CookWx接入Account.txt第十节，正式引用已修正；跨机器/HA/实机未验收范围仍由第十六/十八节及使用说明第九节保留。
验证：从当前AccountServer.exe、AccountServerTest.exe、MysqlCpp.dll及lib/Account.dll读取CodeView GUID/Age，逐个匹配已有PDB并合为symbols-AccountServer-20261026-current.tar.xz；归档成员读回、PDB身份、二进制/INI整理前后摘要一致，删除旧符号包后正式目录仅保留该包。日期代表符号整理时间，不是新构建；本次未启动账号/MySQL/Redis或重复性能测试，既有结果保持原批次范围。
历史符号包名/摘要保留为当时事实，实物不再随当前交付提供。整理清单及校验归〈本流程临时记录，已清理〉。

二十、2026-10-26逐文件性能/正确性检查的执行前计划
确认：用户明确要求完整检查Account客户端及AccountServer服务端，发现bug直接修复、低效方案局部重构，并使用AccountServerTest单元/压力验证。补充现象为登录、刷新约卡1秒，但检查不只限这两个入口。本机C盘MySQL/Redis隔离实例和回环多进程沿用既有授权，正式数据、配置和网关源代码不改。按本次任务直接开发，不新建工作流或沿用旧轮确认点扩大发布；当前未新增通过结果。
基线：冻结101份账号源/工程/文档及876份相关公共文件摘要；使用既有正式构建入口准备私有x64 Release SDK和真实测试网关宿主。先在旧账号实现执行7/9/26/101及117正式30秒刷新，记录实际吞吐、全终态延迟和资源。必要补充独立SQL计数及密码成本，保持600000/120000既有KDF成本、生产认证/在途限额和耐久提交约束。
121 瞬时独立预期：真实服务核心注册101身份并留有在途查询，构造相同UID/会话代次但product=103的撤权通知；本产品应拒绝该通知，原查询仍可结算。随后product=101的同一通知必须正常清除授权。无产品或错误类型同样不能当本产品撤权。
122 瞬时独立预期：当前101身份的已登记查询收到正文product=103的UNAUTHORIZED，须判ACCOUNT_INVALID，不能清除101凭据；相同请求条件下合法101的拒绝须确实撤权。该受控回包只测SDK防错边界，不替代真实网络。
优化候选：保持事务权威和全库撤权串行不变量，减少事务内重复时钟读取/无效写入；刷新仅旋转当前有效槽令牌，避免重复查身份和删除/重插；重复密码登录不无故重写相同验证器；只缓存无绑定参数SQL且限定每连接预算，断连先释放缓存、借用结束后才关闭。具体是否采用以旧版实测、API能力和回归为准，不按猜测移除全局锁或缓存账号/VIP权威。
验证：先以旧客户端复现121/122，再修复并回归；新增SQL生命周期/回滚/参数隔离及更新失效反例按独立预期登记。开发期先相关瞬时和小规模同源网络，最终在当前候选上执行全部已有账号用例及新增项，包含真实180秒VIP、600秒混合稳定、查询阶梯、刷新/认证/超载/生命周期/竞争压力。变更涉及独立Wasm时，两ABI编译及现有桥接/网络分别验证，不以Windows/Node冒充手机或微信实机。
判据：沿用生产预算及既有P95<=500ms/P99<=1000ms、预热后内存增长<=64MiB/句柄<=32/线程<=4，所有已接纳请求唯一终态且不重放。性能对比使用同一私有依赖/网关/业务和MySQL配置，编译不与负载测量并行；完整保留失败与改前数据，不调低断言以制造提速。单项超时和整批看门狗继续有效。证据归〈本流程临时记录，已清理〉及AccountServerTest同名批次。
123 瞬时独立预期（执行前登记）：演示题共有五次尝试。前四次错误分别返回WRONG_ANSWER，订单仍PENDING且剩余4/3/2/1；第五次才EXHAUSTED并剩0，之后即使答对也不能履约。检查MySQL单表UPDATE赋值顺序是否提前用掉一次机会，先以未修订单逻辑复现。
124 瞬时独立预期：两个真实账号交替在同一数据库执行者连续查询，UID/产品/会话严格匹配，不复用上一账号绑定值；无参数SQL预热后，20次查询的Com_stmt_prepare增量不得超过40（每次身份绑定查询1条，另外留准备/观察余量），同时报告真实执行数和耗时。分别记录正常密码登录、刷新和只读状态的SQL计数/耗时，KDF成本不降低；回退时间仍拒绝，未把耗时降低本身当成功。
125 瞬时独立预期：在一次性库的token表插入/更新入口注入确定失败，刷新失败后父槽/子token及clock均回滚，原token仍在线有效；移除故障后刷新只保留新token。预热后只结束本随机库的被测MySQL连接，下一次操作须清理旧连接语句并恢复原UID/有效凭据，不初始化新库或重放写入。用真实SQL只作故障准备及独立观察，不注入SDK成功状态。
开发回归初批23项中22通过，121/122旧版均失败、修复后通过。7号发送器受控早到回包夹具未写既有PRODUCT字段，严格回包核对后暴露夹具缺失；补齐其真实产品102，不放宽SDK校验或降低早到回包断言。正式服务当前始终回显已验证产品。失败原批保留。
126 瞬时独立预期：一个真实Account/NetWork客户端经业务101与独立AccountServer注册，执行2次当前成本密码登录、20次状态查询、20次刷新；每个请求收到唯一成功终态、UID保持注册账号，单独记录每次从发起到SDK结算的毫秒数。注册加登录共3次，仍遵守每根5次/分钟限制；不以降低KDF换取提速，不为登录设置低于安全校验成本的断言，也不把本机数据当UI实测。旧服务与候选分别执行同一测试，原号、超时及异步链路保持相同。
计时修正候选：仅账号服务的已连接网络轮询，将受Windows系统时钟粒度影响的condition_variable短超时，改用CSystem已有sleepPrecise(2)阻塞等待；断网/启动继续有界条件等待。以117及最终全量复测确认吞吐、尾延迟、CPU和资源；不新增线程、忙循环或改网关。
125故障准备修正：MySQL5.6的prepare入口不能安装原计划TRIGGER，初批明确为夹具安装失败；现以一次性库临时外键只准旧token摘要，真实拒绝子token INSERT/UPDATE（1452映射CONFLICT），同时验证父槽、旧token和时间均回滚。移除外键/临时表后才测正常刷新及连接恢复；不改生产schema或MysqlCpp。保留初批失败，不把其计为产品故障。
四业务夹具说明：真实Cook交付程序只复制到本批临时目录，另配本批MySQL随机端口/独立cook_perf_owned库和独立Redis实例，关闭自动启动及无关语音/视频功能；资源根必须在程序目录之外。第一批资源根放在临时程序子目录被Cook正常拒绝，已修正为本批同级目录重测通过。未修改Cook源代码、common配置、正式C盘数据库或Redis数据。

二十一、2026-10-26性能/正确性专项最终记录

本节记录发布前候选验收；后续实际发布、保留依赖兼容验证及发布后结果见第二十二节。

范围与结果：用户要求完整核对账号客户端/服务端，直接修复bug和低效处并做单元、真实接口及压力。本批final-all的x64 Release正式profile为54/54通过（45瞬时、9压力，失败/取消/未执行均0）。100真实等待180秒；106四档各30秒；107四业务90秒；110四业务600秒；117刷新30秒；108/109/111/118认证、容量取消、32轮生命周期和会话竞争均实际执行。四业务共用UID/独立权益、原生NetWork、桌面IPC纯C、原生Peer、禁用、双实例、回环切换等沿原独立断言验证。
新增121/122：先在旧客户端各复现失败，修复后包括跨产品、缺失/错误类型及匹配合法通知/拒绝全部通过。123先在旧订单逻辑复现第四次提前耗尽，修复后五次边界通过。124交替账号/产品不串参数，记录真实MySQL Com_stmt_prepare；125刷新失败回滚、旧token可用、提交新token后旧token拒绝、时间回拨拒绝及预热连接断连重建通过。126通过真实账号/网关/业务101链路逐样本记录2次密码登录、20次状态、20次刷新，UID始终相同。
对比方法：本机隔离MySQL5.6.24、InnoDB耐久提交=1、同一私有网络SDK/测试宿主及同一实际产品服务，编译不与压力测量并行。旧服务的126使用同一新版测试客户端和同一参数，只有服务实现换为冻结旧版；SQL124则将同一测试源码编译进冻结旧服务源/头布局。不是GUI端到端测量，也不是不同硬件上的容量结论。
旧/新单客户端：状态中位124→77.0ms（各20样本）；刷新124→78.0ms（各20样本）；密码登录643.5→556.5ms（各仅2样本，当前范围556至557ms，不能据此声称普遍固定比例提速）。安全密码校验仍是登录主要成本，UI刷新周期、网络RTT及恢复等待另算。
旧/新SQL：20状态查询准备次数161→21；一次当前成本密码登录15→7；一次刷新14→4。本次直接数据库耗时分别为11001us/20次、462079us/次、952us/次，单点时间会受系统/磁盘波动影响。旧124因准备次数超过预先约定上限失败并保留，未改断言。
同条件117首轮对照：旧132.167有效RPS、P95/P99=172/201ms；仅SQL优化候选122.5、200/225ms，说明准备减少不能单独证明网络提速；加入精确阻塞等待后173.267、107/111ms，5214条全部成功。正式全量复测117为172.167有效RPS、P95/P99=108/110ms，5181/5181全部成功，冷却完成不倒灌窗口吞吐。
最终查询阶梯：
queries-1：有效RPS=13.0333，P95/P99=79/93ms，成功/发起=392/392。
queries-4：有效RPS=50.9667，P95/P99=93/94ms，成功/发起=1533/1533。
queries-8：有效RPS=98.2，P95/P99=94/95ms，成功/发起=2954/2954。
queries-16：有效RPS=170.3，P95/P99=109/111ms，成功/发起=5125/5125。
资源判定沿预先阈值：全部已发起请求唯一终态，正常窗口无BUSY/错误/超时/取消；预热后私有内存增长<=64MiB、句柄<=32、线程<=4，逐秒记录服务与发生器。600秒窗口的服务端实际600个样本，首末私有内存增815104字节，句柄-2、线程-3，平均CPU约占单核6.73%。CPU是实际累计CPU时间差，不用任务管理器截图推算；吞吐和尾延迟同看，不宣称当前负载就是系统极限。详细资源曲线/汇总归analysis.json及各窗口resources.csv。
Wasm：从正式rebuild入口新建私有32/64 SDK，独立模块各57项桥接、59项文件式加载检查通过；另用当前公共NetPeer原字节、only重建Account，两ABI各57项桥接及各15项真实TCP/数据库故障恢复通过。三个原生提供方的Account DLL均编译、核对真实导入及纯C/C++生命周期消费通过；真实收发由Test中NetWork/桌面/Peer分别覆盖。Account.cpp库内原生自测（检查编号1至36）返回0。没有把Node当微信真机、ABI消费当全部网络行为。
失败保留：旧121/122、旧123、旧124为明确反例；candidate-01的7缺夹具PRODUCT、初125的TRIGGER安装失败、初103的Cook资源根配置错误均保留原批，修正夹具后重新执行；Emscripten/Node受默认沙箱执行限制的初次启动失败也保留，获得工具执行授权后完成，未改产品成功判定。
环境：只启动本批私有MySQL/Redis及回环多进程。Cook用实际交付EXE的私有副本/独立库、Redis及同级资源根，未读写正式cook数据；其业务源码未改。本批MySQL、Redis正常退出码均0，子进程监视/stop文件按用例核对。原生仅x64 Release，Win32/Debug未执行；无Linux、Android/iOS、微信真机或数据库HA环境，均NOT_RUN；未做Qt实际点击/渲染测量或生产网络体验验收。
复现：AccountServerTest.exe的--all/--cases=121-126仍走同一登记、断言和报告。必须显式传本批MySQL配置、--data、--report、实际服务/测试网关路径及--stress-profile=formal；完整真实命令在final-all/result.json，不采用正式3306端口。构建复用build_standalone_gateway.py、build_gateway_test_hosts.py及原工程MSBuild；Wasm仅既有rebuild_Account/rebuild_NetPeer。临时编排未加入任何正式scripts。
证据根：〈本流程临时记录，已清理〉；测试批次根：〈本流程临时记录，已清理〉。before保存原源/文档，baseline-measured、product-regression-old、order-boundary-baseline、old-sql-and-latency保存改前；final-all/result.json与results.csv为54项最终结果，final-wasm-real-authorized为两ABI真实网络，analysis.json为分项汇总，当时的临时身份/审核记录（已清理；当前发布身份见第二十二、二十三节）核对源码摘要及EXE/DLL/PDB GUID/Age和SHA256。
交付边界：本轮私有final目录含AccountServer.exe、AccountServerTest.exe及匹配MysqlCpp/libmysql；dynamic/<提供方>/bin为三种Account DLL消费组合，public-wasm32/64/sdk为与保留公共NetPeer匹配的Account候选。common现有程序、公共include/lib、正式配置/数据及当前唯一symbols-AccountServer-20261026-current.tar.xz均保持本轮前字节；没有拿旧符号替代新候选PDB，也没有发布网关或其他业务程序。

二十二、2026-10-26发布及实际common回归

授权与范围：用户明确要求“做好了就发布到common吧”。本轮无再次源码修改，发布已通过全量54/54的同一64位Release服务/Test，并同步Account公开原生/静态及两ABI独立Wasm SDK。此前54项与两ABI各15项真实网络结果不冒称本轮重新执行；本轮新增发布组合验证如下。
1. 依赖保留组合：新AccountServer.exe和AccountServerTest.exe与原common MysqlCpp.dll/libmysql.dll组成私有stage，21/21通过。ID=7,9,24,25,26,27,101,102,103,104,112,114,116,117,119,120,121,122,123,124,125，覆盖公开C/C++、断连、schema兼容、三网络提供方、四业务、禁用/多实例、30秒刷新、旧新会话交错、回环切换、产品隔离、五次答题和刷新回滚/重连。使用本批隔离MySQL/Redis，结束均正常；未改3306正式库。
2. 发布前审核：复用src/NetWorkTest/scripts/publish_gateway.py的--products=AccountServer无--publish审核，在release/audit输出RELEASE_AUDIT_OK。两EXE仅导入MysqlCpp和系统DLL，保留MysqlCpp/libmysql组合和PDB逐一匹配，原厂libmysql缺PDB沿原事实记录。
3. 实际common程序：发布后以common/AccountServer/AccountServerTest.exe及同目录实际AccountServer.exe执行7/101/123/125，4/4通过。测试仍显式使用一次性随机库和私有网关宿主，未读取正式AccountServer.ini或修改用户数据；MySQL退出0。
4. 实际公共SDK：空临时目录的纯C/C++消费者通过根lib加载本次Account.dll；根32位及lib/Wasm64SDK的已发布Account/保留NetPeer分别通过57项桥接。两ABI身份与依赖摘要检查通过，NetPeer、NetSender及其他网络SDK原字节保持。
精确变化共12文件：common两个EXE；根Account.dll/.lib/.pdb；静态池Account.lib/.pdb；32/64 AccountAPI.js及Account.wasm；最新符号包。协议JS和原生公开头未变。AccountServer.ini、MysqlCpp.dll、libmysql.dll、network-third-party.txt保留原字节，生产数据、网关/其他业务程序未替换。
符号：symbols-AccountServer-20261026-performance.tar.xz，4027972字节，内含AccountServer.pdb、AccountServerTest.pdb、MysqlCpp.pdb、Account.pdb四项；归档原字节读回及全部实际PE/PDB GUID/Age核对通过，common仅此一份符号包。旧包已备份至本轮release/before后删除。
当前关键产物身份：
common/AccountServer/AccountServer.exe SHA256=dd3cc2c62dbb2c8f2201acd9f6ba1c77b98a09826394027969d92dfb0c2e44c2
common/AccountServer/AccountServerTest.exe SHA256=b55cdc56594ad5ae2cd406a9425d253926e0ec24d53211a73e3cab223f66a0d3
lib/Account.dll SHA256=1eb846e9c4fe7d8b18d558f5d05a7c3c3583fb31b2bad2a83ab8b7da3819ed28
lib/Account.wasm SHA256=6afd67e73b37eae55225f49121fe743c15a3a9a9c3a1788d6daaed9f27b703dd
lib/Wasm64SDK/lib/Account.wasm SHA256=01db2c82e92e9879cb4572ab1c696ca2ce3c593f3cbf7592019d24737e6d8e96
common/AccountServer/symbols-AccountServer-20261026-performance.tar.xz SHA256=dcd5e506f250a4073d57dbc87be7436485ee4ea0af3830b9bb4df6e6d814d315
证据：〈本流程临时记录，已清理〉；before保存旧程序、SDK、符号和文档；当时的临时身份/审核记录（已清理；当前发布身份见第二十二、二十三节）为既有发布审核；installed-sdk-checks为实际公开DLL及Wasm验证。兼容与实际common原始结果分别在AccountServerTest同名专项下release-retained-runtime和release-common-smoke/result.json。原当时的临时身份/审核记录（已清理；当前发布身份见第二十二、二十三节）仍作为发布前候选记录保留，本次部署以当时的临时身份/审核记录（已清理；当前发布身份见第二十二、二十三节）为准。
原54项压力结果、性能数据及未测Linux/手机/微信真机等边界沿第二十一节，不把发布等同远端部署或增加平台验收。

二十三、工作流结束记录（2026-10-26）

授权与对象：用户明确要求“结束工作流”，对象为common/AccountServer/账号网关接入整改；按工程软件开发工作流第十一节执行结束和临时项删除，不是暂停或退出，也不新增构建/测试/发布。
业务结果：接口整改、多个业务接入、统一NetSender与独立Account Wasm、客户端状态隔离及本轮性能/正确性修复已完成并按授权发布。最终正式全量54/54（45瞬时/9压力，含真实180秒和600秒）；两ABI各15项真实网络及桥接；保留MySQL运行库的21/21兼容、实际common发布后4/4和公开SDK消费均通过。具体范围、失败发现与修复、数据及限制保留在前文，结束清理不等于补做未测环境。
清理范围：工作流整个目录；Account、AccountServer、AccountServerTest的本流程R1目录；本次性能/符号整理专项；有明确构建输出或桥接记录的本流程Wasm目录。清点为162个归属目录、约16.86GiB。包含原始报告/日志、一次性数据库/Redis数据、私有SDK/EXE/PDB、脚本、试运行副本、诊断及备份。其他工作流和归属不明的旧缓存不在删除范围；4个日志轮转符号链接只移除链接，随后随所属测试目录清理其本流程日志，不沿链接处理外部目录。
结束前已核对没有本流程运行进程；正式源码、可复用测试、common发布、公共SDK、正式配置/数据和最新完整符号均保留。原始证据及旧备份已按用户明确确认删除；历史占位符不再指向可读取材料；不重建工作笔记、恢复文件或临时归档。
清理状态：已完成。初次请求被自动审批拦截后，用户明确确认“确认清理上述范围”，授权永久删除清单中的162个目录（约18GB）。首次清理64个，其余98个仅因Windows权限受限，提升执行权限后全部清理。162个目标逐一确认已不存在；973份正式源码/可复用测试/发布/SDK及配置的综合SHA256与清理前一致（b55508ff07ec10c6c3bdf39f7d0aee5326c5ca5debe566a5e377478b6cbc6d54）。工作流目录、原始报告、临时构建、脚本和备份均按明确范围删除，未重建恢复文件或临时归档；其他工作流未删除。
工作流结束时的精确发布12项身份（本节为历史批次；后续网络依赖更新见第二十四节）：
common/AccountServer/AccountServer.exe SHA256=dd3cc2c62dbb2c8f2201acd9f6ba1c77b98a09826394027969d92dfb0c2e44c2
common/AccountServer/AccountServerTest.exe SHA256=b55cdc56594ad5ae2cd406a9425d253926e0ec24d53211a73e3cab223f66a0d3
lib/Account.dll SHA256=1eb846e9c4fe7d8b18d558f5d05a7c3c3583fb31b2bad2a83ab8b7da3819ed28
lib/Account.lib SHA256=849ef24314646ed8f8caa958efa5fcd77dacab8057f82a876d639a3e42e4fa26
lib/Account.pdb SHA256=b246a6dc37bce231db2a0c6f5747d9832d6a1e875481b8c446bf3bc796d9f6ec
lib/StandaloneNetwork/x64/Release/libs/Account.lib SHA256=155eb28ad4061293903d032d90f89f3d02a6e0f915b4af9d5211be0a1b831084
lib/StandaloneNetwork/x64/Release/libs/Account.pdb SHA256=c07f195b5c829d8b9c025c2967119811e8f80fb40517537b9006a00dd4a966ec
include/Account/AccountAPI.js SHA256=0ce629435252a23729c687866c9bf8f15196b787bfe6c5cf9f9a449cfa27f922
lib/Account.wasm SHA256=6afd67e73b37eae55225f49121fe743c15a3a9a9c3a1788d6daaed9f27b703dd
lib/Wasm64SDK/include/Account/AccountAPI.js SHA256=8bfd4e63a671c46992d901d5d76574ed0b3aa3b9cab95238d847c23d27e05375
lib/Wasm64SDK/lib/Account.wasm SHA256=01db2c82e92e9879cb4572ab1c696ca2ce3c593f3cbf7592019d24737e6d8e96
common/AccountServer/symbols-AccountServer-20261026-performance.tar.xz SHA256=dcd5e506f250a4073d57dbc87be7436485ee4ea0af3830b9bb4df6e6d814d315
当前四模块匹配符号身份：
common/AccountServer/AccountServer.exe：PDB GUID=a01615ef22710b46863870f2fd771e6e，Age=5
common/AccountServer/AccountServerTest.exe：PDB GUID=e2a01ca6f651b9469b5014a5b9353edc，Age=8
common/AccountServer/MysqlCpp.dll：PDB GUID=4bc3beebbf608f4288adbf410015965e，Age=1
lib/Account.dll：PDB GUID=bbf1bda4596e4e469b2d4742f319d6cf，Age=1
symbols-AccountServer-20261026-performance.tar.xz为工作流结束当时的完整包，后续批次替换见第二十四节；libmysql为原厂无PDB模块，未伪造符号。工作流结束后的新工作按新任务授权及现行规范进行，不能用已删除过程记录恢复授权。

二十四、2026-10-26网络依赖更新及AccountServer发布

授权：用户明确NetSender须自行编译、不作为common独立产品发布；Account是客户端二次开发库，本批只整理源码而不重编/发布客户端SDK；要求补齐服务端发布并更新文档。本批是新的依赖更新任务，原账号工作流保持结束。
核对：网络通信规范4.29、工程规范2.29、仓库说明2.25及新网关复查说明1.1。共同NetSender接口和协议保持，本批没有修改Account、AccountServer、AccountServerTest或网关业务源码；src/NetSender的托管队列等内部代码通过新编静态库进入服务/Test。生产服务接入链为NetSenderService→ProcessWork→网关，不包含NetWork/NetPeer客户端宿主。
构建：新的私有SDK从源编译CORE网络依赖及Cini，包括最新src/NetSender；既有MysqlCpp导入库及仅Test消费的Account静态库/PDB复制到私有SDK。两应用x64 Release全新编译链接，测试网关宿主与其使用同一新SDK。Account原生/Wasm、根公共include/lib和其他common产品本批没有编译发布。构建后的源文件摘要在发布前再次核对，运行库组合始终使用原common MysqlCpp.dll和libmysql.dll。
发布前功能：--instant，45/45通过，含1至27、101至105、112至116、119至126；覆盖C/C++ Account、桌面IPC/NetWork/Peer、四真实业务产品隔离、取消、重启、多实例、会话竞争通知、SQL缓存/断连/事务回滚及单客户端分项耗时。该批测试程序退出0。临时外层调度器首次在Redis正常SHUTDOWN的连接复位处中断收尾，已修复该处理，补做自有MySQL正常关闭并核对进程退出0；45项原始PASS记录保留，没有改生产代码或放宽测试预期。
发布前压力：正式参数执行106/107/108/109/111/117/118，7/7通过；含1/4/8/16客户端每档30秒查询、四业务90秒混合、生产认证限流、在途容量/取消/撤压恢复、32轮生命周期、16客户端30秒刷新和多来源登录/刷新/退出竞争。未缩短阶段或放宽限额、期限、成功/资源标准；本批没有重跑100的180秒实际到期及110的600秒持续负载，旧54项全量结果仅保留其原批次含义。
发布审核：publish_gateway.py --products=AccountServer只读审核RELEASE_AUDIT_OK；两个EXE的非系统导入只有MysqlCpp.dll，实际四模块PE/PDB GUID/Age匹配；原厂libmysql无PDB保持原事实。先验证新程序和原数据库DLL组合，再替换common/AccountServer/AccountServer.exe、AccountServerTest.exe及最新符号包。AccountServer.ini、MysqlCpp.dll、libmysql.dll、network-third-party.txt逐字节保留。未替换Account库、NetSender独立产物、网关或其他业务程序，未部署远端机器。
发布后：实际common两个EXE执行7/101/123/125/126，5/5通过；核对公开账号ABI、真实端到端请求、答题耗尽边界、刷新原子回滚/连接恢复及登录/查询/刷新耗时。三批均使用本轮新启动的127.0.0.1非3306独立MySQL；四业务批次还使用非6379独立Redis和私有Cook配置/资源目录。生产数据库、Redis和正式服务配置未使用，结束自有MySQL/Redis均正常退出0。
当前精确身份：
common/AccountServer/AccountServer.exe SHA256=9900b4e87d7450ac969ead2d94b45a842c4a426868f2c93b7da45b49bee50305
AccountServer.pdb GUID=fc1e3ff76a257641abb6ca6174a23843，Age=1
common/AccountServer/AccountServerTest.exe SHA256=269e0285fb55a90bb452b2fb820cf330aac8759238cab6919996fcd7836c7199
AccountServerTest.pdb GUID=1df24b0e443ecd43bf4352a106a4f985，Age=1
本批正式压力的窗口数据（RPS只计算窗口内有效成功，P99包含结算终态）：
queries-1.csv：有效RPS=13.3667，P95/P99=79/81ms，成功/发出=402/402，失败/超时=0/0。
queries-4.csv：有效RPS=51.4333，P95/P99=92/94ms，成功/发出=1547/1547，失败/超时=0/0。
queries-8.csv：有效RPS=100.833，P95/P99=93/95ms，成功/发出=3033/3033，失败/超时=0/0。
queries-16.csv：有效RPS=171.933，P95/P99=109/111ms，成功/发出=5174/5174，失败/超时=0/0。
refresh.csv：有效RPS=173.2，P95/P99=107/109ms，成功/发出=5212/5212，失败/超时=0/0。
common/AccountServer/symbols-AccountServer-20261026-network-refresh.tar.xz SHA256=94758aed99a428fb7883f448de0285f06848c7fd8653e26acc45da2583bd9d47
符号包3975932字节，内含AccountServer.pdb、AccountServerTest.pdb、MysqlCpp.pdb及保留的Account.pdb；逐项原字节回读及PE/PDB匹配通过后删除旧performance包，common仅保留这一份最新完整符号包。保留Account.pdb不代表本轮发布其客户端SDK。
原始证据清理：本批构建/审核/测试记录、SQL与网络原始指标、隔离数据库及before备份，按用户2026-10-26“结束工作流”指令纳入第二十五节的删除范围。发布摘要、PDB身份、实际用例数、压力数据和限制保留在本节；原始目录清理后不再可读，不作为恢复依据。
边界：本机Windows x64回环多进程测试，未测试本批32位、Linux、Android/iOS/微信真机、远端或数据库HA；上层调用代码无须因本批重链接改动，实际GUI及远端网络的耗时不从本机回归推定。

二十五、网络依赖更新任务结束记录（2026-10-26）

授权与结果：用户明确“结束工作流”。结束对象为本次network-refresh-20261026依赖重编及AccountServer发布任务；不重开已结束的账号网关接入整改工作流。45/45功能、7/7正式压力及实际common的5/5回归通过，当前两个EXE和完整符号身份仍以第二十四节为准。关闭本批不增加未测平台或600秒持续负载的验证声明。
删除目标仅两项（含各自全部子项）：
D:/xueyelingshuang/src/temp/AccountServer/native/exe/release/network-refresh-20261026
D:/xueyelingshuang/src/temp/AccountServerTest/native/exe/release/network-refresh-20261026
归属依据：本会话创建的私有依赖/应用构建、测试宿主、隔离MySQL/Redis与Cook资源、三批报告/日志、一次性脚本、审计和改前备份均在这两处；清点约929MiB。两目录及子项无符号链接/联接，结束前进程查询确认无本批构建/测试/数据库进程运行，不停止其他任务或用户程序。
保留范围：正式Account/AccountServer/AccountServerTest及网络源码、可复用测试、公共include/lib、common当前程序/运行库/配置/许可、需求/开发/测试/使用说明和唯一最新符号包。本批不修改正式数据、不删除其他工作流、不保留临时目录副本或恢复文件。删除前后校验正式源码、可复用测试、当前发布及SDK摘要；最终清理状态见本文件开头“网络依赖更新收尾状态”。
结束后核验：两处删除目标均不存在；210份正式源码/可复用测试、当前发布及Account公共SDK文件的逐项SHA256与删除前一致，综合SHA256=889268335e939acbe7715929f27947a1794268bbc550fd260a752d64be3bf46a。本批无遗留待清理项；不重建临时记录或恢复目录。

二十六、网关1.2、跨平台入口及Account测试拆分（2026-12-06）

1. 测试环境、计划和边界。
本批先修改接口/所有权/构建入口并做初测，修复实际失败后补充独立Account测试、事件唤醒、工作池容量及并行NetWork链路，最后运行合并回归。Windows x64 Release、VS2013/MSBuild12；MySQL8.4.13使用C盘现有程序，但数据目录在本批src/temp下独占新建，仅监听127.0.0.1:33986，各用例新建随机库。未使用正式数据库或Redis。
Wasm由Emscripten3.1.74生成，Node分别加载wasm32和Memory64；CMake使用已准备SDK及NMake。不使用tools/wasm或额外构建脚本。源码、依赖和测试身份各自配套，运行日志不包含测试凭据正文。
本机四产品转发使用正式代理和测试专用业务壳，验证路由/隔离而非Cook等产品业务。没有Linux、Linux ARM、macOS、Android、iOS、微信设备或多机/HA环境；这些平台只检查源码与构建选择，不能登记实编、实机或HA通过。

2. AccountTest 独立客户端结果见 src/AccountTest/AccountTest/AccountTest.h。

3. AccountServerTest完整结果。
选择1-27,100-129，共57项，46瞬时/11压力。完整合并执行两轮均57 PASS，最终server-combined-final.csv无FAIL/CANCELLED/NOT_RUN。最后注释/排版整理后追加127-129复验，server-format-regression.csv三项通过。所有相关测试二进制编译成功。
范围：MySQL初始化/升级、账号与产品会话、登录/VIP/订单/改密、事务取消回滚、断连重连、共享认证预算、同根FIFO及查询预留、真实180秒VIP到期、桌面IPC+ClientManager/Guard、原生NetWork/NetPeer、四产品并发、过载/取消恢复、持续负载资源曲线、服务重启、双账号实例共享权威及本机整组切换。
新增127：早到通知、短期限、八生产者八万队列元素的唯一交付，独立运行还验证自定义AccountServerExecution宿主。
新增128：四产品四账号、两个数据库worker，125批每批32项共4000真实查询；逐项核对用户/产品、拒绝以正文伪造产品、根来源FIFO及取消后的恢复，无遗留在途预算。
新增129：实际NetWork client配置并行模式，Account适配发送回调使用send；账号对象仍只在owner处理完成。105改为合法串行post合同，仍覆盖预留与实际提交次序相反。
压力参数为development、duration-ms=10000、stage-ms=3000、cycles=4；真实180秒到期独立保留，不能把10秒资源观察写成600秒或数小时稳定性验证。
本批根：src/temp/AccountServer/modernization-20261206。最终报告server-combined-final.csv，运行输出server-combined-final.log；附属数据以各CSV的database字段对应INI加.network目录为准。两轮报告保留可比较，不覆盖失败证据。

4. 实际发现与修复记录。
初测MySQL8.4对prepared START TRANSACTION返回1295，改用MysqlCpp事务API后事务、取消、回滚、提交未知和断线恢复通过；测试SQL计数使用SHOW GLOBAL STATUS的Com_stmt_prepare，不依赖MySQL8.4已删除的旧information_schema计数表。
网关1.2的NetWork串行/并行提交合同变化，旧混用测试修正为分别验证post和send；容量拒绝测试只要求Account同步返回NI_LIMIT_EXCEEDED，已接纳网络请求的取消允许按合同异步终态。
双夹具首次失败来自共享scope及过长Windows控制路径；为每夹具生成独立scope并缩短控制路径，116/120及两轮全量回归通过。隔离网关重启测试的64位随机身份用BigInt检查非零/不同，不再假设数值递增；gateway-registration/report-v2.json通过。
独立Wasm附加检查首次错误复用已经取消的原号，接口正确拒绝；修正测试使用新的原号，再验证迟到和断代，不放宽SDK合同。Memory64运行使用当前Node支持的默认开关；旧实验参数被Node拒绝不是模块失败。
源码检查补齐测试转发器异常析构时先shutdown服务再释放监听器；最后合并回归57项及局部复验通过。测试代码的跨平台能力限制显式报告，不把不可用资源样本当成零开销。

5. 性能观测及限制。
最终本机真实单客户端case126的登录两样本为136、137毫秒；状态20样本为1至4毫秒，刷新20样本为4至9毫秒。原始样本见test-data/account_test_bec3e4a229a62e39a49eafdb.ini.network/single-client-latency.csv。Windows密码推导保持相同PBKDF2算法/轮数与持久化格式，分别核对已知向量及便携实现。不能把本机少量样本当作所有平台、网络和压力下的延迟保证。
同一owner下的Account不额外加锁；服务器以有界队列、原子状态和事件通知连接执行者。数据库事务锁及外部提供商耗时仍存在，本批没有把数据库一致性或密码强度换成吞吐。正式长期压力和目标硬件验收仍需独立运行。

6. 交付范围。
生产AccountServer x64编译成功；AccountTest、AccountServerTest及隔离网关夹具均由当前SDK重新链接。独立Account wasm32为201745字节，Memory64为207012字节（最终dll only构建），配套JS及摘要在各私有SDK根。
本轮未覆盖common中的EXE/DLL/符号，也未发布网关或业务产品；只更新源码、可复用测试及这四篇文档。最新验证文件保留在两个modernization-20261206目录，正式部署不可直接混用历史common EXE和本轮SDK。

二十七、固定十万轮增量回归（2026-12-06）
范围：用户要求统一100000轮，明确不处理旧账号。删除旧可变轮数/FNV计算及迁移；用例11退役，新增瞬时白盒130，总目录仍57项。之前第二十六节的57项是修改前结果，不能覆盖到本次。
独立预期：密码password-123、盐0123456789abcdef0123456789abcdef、PBKDF2-HMAC-SHA256、100000轮、32字节，Python/OpenSSL预先生成校验值51989a98bc0c06a7010e0389c8070ca63e3d55ccedbc0857562e77c4a15da182。含NUL输入另与便携实现交叉验证。
新增130：两个相同密码注册账号的盐及校验值不同，错误密码拒绝，正确密码保持身份；密码注册、第三方和短信开户的数据库轮数均为100000；手机绑定、改密短信验证和新密码提交走完整流程，改密后轮数100000、盐和校验值更新、旧密码拒绝且新密码成功。
本次选择1-10,12-27,101-130，共56项（46瞬时、10压力），development、duration-ms=10000、stage-ms=3000、cycles=4。未重复180秒到期用例100，其计时逻辑未修改。实际56/56 PASS，0失败/取消/未运行，进程退出0；Windows x64本机隔离MySQL33986，测试根src/temp/AccountServer/modernization-20261206/password-100k。
实际日志：password-100k/server-build.log、test-build.log及fixture-build-2.log均编译成功，regression.csv记录56项结果，regression.log为执行输出；夹具第一次构建仅缺少显式OpenSSL路径，补齐既有工具路径后成功，未修改网关实现。
case126的本机两次完整密码登录为29、31毫秒；20次查询为1至10毫秒、20次刷新为4至8毫秒。数据源：src/temp/AccountServer/modernization-20261206/test-data/account_test_46da3c55d1d43aec3493d32a.ini.network/single-client-latency.csv。这是本机开发回归样本，不代表远程网络或目标硬件固定时延。
未重新执行客户端/Wasm用例，Account客户端和网络实现未修改；本次生产源码改动只在AccountServer密码计算及存取路径。固定轮数同时用于Windows和便携密码计算调用，但其他OS无运行环境，未登记实机通过。

二十八、AccountServer Release x64编译警告修复（2026-12-06 10:13）
原因：静态Connector/C++依赖的声明宏没有随MysqlCpp公开入口传递，SQLException::sql_state和SQLUnsupportedOptionException::option因此被按DLL类成员检查。修复位于MysqlCpp正式API头，未修改第三方源码或抑制警告。
公共SDK在首次only构建时不完整，缺少CStringManager等头/库；随后按AccountServer version_release的NetSender、CDump、Cini、MysqlCpp 64 lib release same顺序重新准备，全部成功。SDK中的MysqlCppAPI.h与修复源码字节完全一致。
完整Rebuild AccountServer Release x64通过：0警告、0错误。验证使用本次临时targets启用编译及链接/WX，正式工程不持有该临时文件依赖。首次通过CL环境变量设置/WX被VS默认/WX-覆盖并产生D9025，已修正验证方式后重跑；最终日志accountserver-release-x64-final.log没有任何warning/error诊断，/WX实际生效。
输出lib/AccountServer.exe，--help启动退出0；PE依赖未包含mysqlcppconn.dll或MysqlCpp.dll，与静态链接方式一致。本次没有业务算法变化，未重跑数据库压力；未发布common程序。结果及摘要位于src/temp/AccountServer/modernization-20261206/warning-review/result.json，构建日志、SDK依赖日志和启动输出保留在同目录。

二十九、AccountServer 1.1 发布核验（2026-12-06）
发布文件与 lib 下的 x64 Release 程序和 MySQL 客户端逐字节核对。从 common/AccountServer 运行 --help，并通过 --initialize-only 显式指定临时 INI，分别连接仅在回环监听的隔离 MySQL 5.6.24 和 8.4.13。两次均退出 0，输出 ACCOUNT_DATABASE_READY，独立 SQL 查询均得到 schema 6 和 11 张表。
目录中保留的 2026-10-26 测试程序能列出用例，其用例 1 在 MySQL 5.6.24 通过。在 8.4.13 上，发布前后两种客户端 DLL 组合均在该旧用例打开测试库时失败。本次核验仅覆盖发布产物、启动、数据库初始化和上述用例。
唯一符号包 symbols-AccountServer-1.1-x64-20261206.tar.xz 已解包核对 PDB 原始字节与 PE 的 GUID/Age，包含新服务、保留的测试程序、MysqlCpp.dll 及已有的客户端 Account.dll 的匹配符号。供应包中的 libmysql.dll 没有配套 PDB。
AccountServer1.1.exe SHA256=ebd1781799a86b86af981bce29f8ac205c854718db484b8cefb8623cd6227cc2
libmysql.dll SHA256=f861eec380c8d76e24df6565981b24db1845a732d60d4090eaf316a8ac4b72b4
symbols-AccountServer-1.1-x64-20261206.tar.xz SHA256=4a4b7e65eb8eb71bb9c9982a7a6001e6180156d4722a825a41037e21eea8c419

三十、2026-12-06 新版 MysqlCpp、只读查询与锁超时回归
环境为 Windows x64 Release、回环 MySQL 8.4.13，真实网关为 1.2。对照组使用改动前的账号源码，两组均使用同批新版 MysqlCpp 和相同网关。生产服务静态链接 MysqlCpp，真实网关测试使用同源的独立账号服务测试进程。Account 和 AccountServer 均无 HiRedis 调用。
服务端主线程预初始化驱动。状态/VIP 查询在 READ COMMITTED 和 REPEATABLE READ 下可从一条 SQL 快照读取当前秒、会话及对应产品的权益。case131 用独立写事务模拟禁用账号与推进 UTC，检查提交、回滚、回拨和撤权。另在 READ UNCOMMITTED 与 SERIALIZABLE 实测原事务路径会等待并按期返回 ACCOUNT_BUSY。曾复现行锁等待及客户端读取均为 2 秒时先丢失 MySQL 连接，读超时调整为 4 秒后得到服务端 1205，锁释放后同一服务可继续查询。行锁限时保留 2 秒。
本批 44 个不同用例全部通过。34 项数据库和工作池用例，9 项独立网关用例，以及 1 项真实等待 180 秒的权益到期用例。包含数学题答对一次续 180 秒、重复提交不重复续期、四产品隔离、双账号服务可见性、令牌轮换及失效、提供商许可回收。case131 在 MySQL 的四种隔离级别下均通过。
case128 共五对交替执行。两个工作线程服务四个产品，每批 32 个、每轮 4000 个状态请求，并校验顺序、产品归属、取消和撤压后轮换。处理时间中位数 4200 → 3624 ms，按中位数折算 952.4 → 1103.8 请求/秒。此项只测服务端工作池。
case126 在真实网关上交替运行十二对。下列为改前 → 改后，每格按中位数 / P95 / 最大值记录，单位为毫秒，P95 取最近秩。
密码登录，每组 24 次，39.5 / 53 / 57 → 39 / 49 / 107。
账号状态，每组 240 次，4 / 4 / 6 → 3 / 4 / 4。
令牌刷新，每组 240 次，8 / 12 / 41 → 8 / 10 / 29。
密码仍使用十万轮 PBKDF2。当前样本来自本机开发环境，不能据此定位线上所报的一秒停顿。原始 CSV 和汇总位于 src/temp/AccountServer/perf-20261206-2114/。本轮未运行异地链路、移动设备或长时间线上负载。
*/

/* 2026-12-07 Windows x64 Release，桌面网关 1.2 冷启动修复后的账号接入回归。
使用同批测试身份的 Guard、客户端/服务端 Manager、账号服务和产品转发夹具，连接独立回环 MySQL 8.4.13。
AccountTest 1–6 通过。AccountServerTest 101、102、103、112、114 全部通过，覆盖 NetWork、桌面 IPC、NetPeer、四产品隔离及账号服务重启恢复。
102 由测试宿主先启动隔离桌面网关，再绑定其 PID，以纯 C Account 执行注册、登录、VIP 履约、刷新及退出。
受限 Windows 作业的创建回退由 NetGatewayTest 214 单独验证，35 个启动策略断言通过。账号回环报告见 src/temp/AccountGatewayReview-20261207/run-wli_18mn/report.csv。
*/