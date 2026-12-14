#pragma once
#include <stdint.h>

/*
CookServerTest 测试文档
当前 Windows x64 Release 测试程序由 CookServerTest.sln 生成至 lib/CookServerTest1.1.exe。以下按批次保留当时的测试记录和产物路径。

2026-12-12　Windows x64 静态媒体与数据库客户端
以 version_release.sh 准备 SDK，VS2013 Release|x64 构建两服务与测试程序。分别检查 PE 导入表和启动就绪时的实际模块。startup_dependency_test.js 从仅有服务 EXE 的目录启动，验证数据库端口错误、HTTP 端口冲突、子进程重新就绪及主进程正常退出。MySQL 5.7.44 静态客户端使用 caching_sha2_password 账号与隔离的 MySQL 8.4.13 建立 TLS 会话并执行查询。
本批原生功能 88 项通过，另执行并发压力、17 项独立媒体 HTTP 检查和 11 项后台转码检查。video_optimization_test.js 使用旧 HTTP 接口验证真实 H.264/AAC 转码、12 次跳转、JPEG 缩略图、重启复用及取消清理。此接口使用本地测试账号，只能查询处理状态；正式播放授权与完整文件哈希比对位于 gateway_v3_smoke.js --http-video。测试 MySQL 均在批次结束后退出。

2026-12-12　Windows 静态链接与媒体请求计时
Release|x64 在没有 MysqlCpp.dll、HiRedis.dll 的隔离目录连接 MySQL 8.4.13 和 Redis 8.10.3。CookServer 自动启动和回收 CookHttpServer，另以 --verify-playback、--verify-poster-cache、--verify-ipc-memory 核验解码、缓存、IPC 容量及回收。
gateway_v3_smoke.js --http-video --performance 使用实际网关、AccountServer 和 CookWx Wasm。每种媒体地址连续访问 32 次，校验地址复用和核验耗时加工作线程排队耗时等于总排队耗时。另用 4 个业务客户端任务发送 80 个请求，同时 8 个下载任务读取并逐字节核对 96 个 HTTP Range。测试报告分别保存业务处理时间、排队时间和客户端往返时间。
同机原发布包与最终包对照中，分段地址和缩略图地址的热缓存业务 P95 从 7、9 毫秒均降至 2 毫秒。视频详情的新版 P95 为 1 毫秒。首次缩略图从 42 毫秒降至 4 毫秒。混合业务 P95 从 34 毫秒降至 1 毫秒，本次新版 80 个样本的最大值为 1 毫秒。该对照复用同一已转码视频，生产公网和真机时延需要现场采样。最终包通过 88 项原生功能用例、160 次并发压力请求和 24 项真实网关与媒体联调检查。

2026-12-08　MySQL 8.4.13 与 Redis 8.10.3 启动回归
2 GiB 配置回归：CookServerTest1.1.exe --verify-ipc-memory 使用正式 ProcessWork 配置，在真实本地通道校验 128 条 128 KiB 正文的顺序及字节，拒绝超长 1 字节，制造积压确认背压并恢复，峰值 64 块，空闲后回收至 8 块。--verify-poster-cache 校验图片替换、双限淘汰、超大图片及禁用。
同机隔离测试在网关就绪后采样 Windows PrivateMemorySize64：CookServer 从 57131008 降至 53641216 字节，CookHttpServer 从 23187456 降至 18681856 字节。该采样未包含外部服务和实际视频转码峰值。video_http_test.js 的 17 项媒体测试包含 16 客户端并发 Range 校验。
仓库根目录运行 node src/CookServerTest/CookServerTest/startup_dependency_test.js，可选参数为候选程序目录。
媒体启动回归占用本地媒体端口，检查 CookServer 控制台转述监听地址和 EADDRINUSE、回收本次私有目录；释放端口后用同一配置重新启动并等待媒体和网关就绪。
测试使用独占临时数据目录和空闲的本机 33841、6379 端口。已有 mysqld、Cook 配错端口时，验证标准错误包含 MySQL 地址和期限，返回 1；配置 2500 毫秒时本次实测 2585 毫秒。改回发布配置后验证媒体进程就绪、真实网关注册、CookServer 正常退出和测试 MySQL 关闭。

2026-12-07　网关快照更新后重新发布 Windows x64 Release
执行 src/CookServer/version_release.sh x64 编译仓库 lib 依赖后，以 VS2013 MSBuild 的 Release|x64 配置重建 CookServer.sln。CookServer 改用 MysqlCpp 和 HiRedis 连接池 init、acquire 的本次调用错误输出参数。编译器对 FFmpeg 的 rational.h 报代码页 936 的 C4819 警告。
使用本批程序和运行库执行 CookServerTest，88 项功能全部通过，160 次压力请求全部成功。使用实际 NetServerManager、AccountServer 和 CookWx 包内 Wasm 的本机联调通过 27 项，覆盖登录、VIP、并发业务与媒体读取、HTTP 子进程随父进程退出。MySQL 8.4.13 正常关闭，系统复查无遗留 mysqld。
已核对发布目录的 2 个 EXE、8 个运行库与 lib 的 SHA-256 以及 x64 PE 标识，符号包内三份 PDB 均与对应 EXE 的标识匹配。CookServer1.1.exe 的 SHA-256 为 3dbb892b43effd751595664ad2a15ef872190097a41bdfa158f236d42d576bcb，CookHttpServer1.1.exe 为 b961efffc67c6b54841ddca9283476647baf1cc709657b54b8eda61fadee7688。

2026-12-07　CookServer 原生 Redis 恢复命令（Windows x64 Release）
在仓库根目录执行 node src/CookServerTest/CookServerTest/redis_recovery_test.js，默认测试 common/CookServer 发布程序。用独立的 MySQL 8.4.13 和 Redis 验证了二进制快照、缺失键与空值的区别、TTL 备份、SHA-256、RDB 落盘、保留无关键及 MySQL 源数据。高版本比较覆盖了 2^53 与 2^53+1；错误版本、缺少配置或快照、输出路径相同、文件已存在以及 Redis 拒绝 SAVE 均按预期退出。已确认测试数据库进程关闭。

2026-12-07　桌面网关启动更新后的 Cook 接入核验
此次 Windows 改动位于桌面 NetSender 和 NetClientManagerGuard 的冷启动路径。CookWx 使用包内 NetPeer 和 wx.TCPSocket，CookServer 通过 NetSenderService 查找并注册到 NetServerManager，CookHttpServer 由 CookServer 管理。本次使用现有发布包。
本机使用 CookWx 包内 Wasm、真实 TCP、NetServerManager 1.2、AccountServer 1.1 和 CookServer 1.1。两轮联调各通过 27 项，覆盖登录、VIP、超过 30 秒的断线恢复、并发业务与媒体读取、父进程退出时回收 HTTP 子进程。CookWx 自检串行复跑 306/306 通过。此次客户端由 Node TCP 测试宿主驱动。
首轮发现 Windows MySQL 8.4.13 的监控进程退出后，数据库子进程仍在运行，已核实归属并正常关闭。修正 CookWxTest 后，第二轮的 PID 文件与数据库进程一致，MySQL 日志记录正常关闭，系统复查 mysqld 数量为 0。

2026-12-07　CookServer 1.1 并发、账号与播放器回归（Windows x64 Release）
使用当前发布的 NetServerManager 1.2、AccountServer 1.1、隔离 MySQL 8.4 和 Redis。客户端装配本批 NetPeer/Account Wasm。使用本机回环网络，媒体采用测试目录中的样例与已编码夹具。
CookServerTest 原生功能 88/88 通过，160 次并发请求通过，失败 0，平均 48 ms，最大 99 ms。实际网关与媒体联调 38 项通过，其中 8 个 HTTP 读者发出 96 次 Range 请求，同时执行 80 次已授权业务请求，业务往返 P95 为 93 ms，HTTP 首字节 P95 为 94 ms。覆盖账号/VIP、心跳失联恢复、播放时间定位、缩略图、男女声与父子进程退出。
受控 CTask 批次 9 项通过，包括语音运行时继续处理普通请求、两个账号并发读写、取消和主动断代后恢复、同一分片及封面并发读取，以及带任务退出。小程序 306 项自检通过，包括慢预取跨边界、命中缓存时并行淘汰其他文件、旧代请求延迟结束。微信开发者工具编译器通过 28 份 WXML 和 34 份 WXSS。
微信官方模拟器（Windows、本机回环）实际登录并显示普通账号 VIP0。播放 132.748 秒样例，首帧 511 ms；播放时钟跨过 3 秒分片后拖回开头，解码器在 553 ms 后确认位置为 0.194 秒。回拖前后缓存命中由 3 增至 4，累计下载均为 720315 字节。此批已订阅模拟器控制台，未记录运行期异常、未处理拒绝或控制台警告。首帧和回拖均为本次样例的单次观测。复跑真实模拟器用同一入口加 --video --http-video。
Windows 复跑入口为 src/CookWxTest/scripts/gateway_v3_smoke.js（--http-video --voice --vip --recovery --performance --reliability；--threading 独立批次）。命令行联调以真实 Wasm 配合 Node TCP 宿主执行。手机帧率、运营商网络下的首帧与回拖时延均须真机采样。
本批三份 EXE 的 PDB 随发布包提供；链接器提示静态依赖 CTaskThreadManager、ProcessWork、Semaphore 缺少各自的对象调试符号，因此这些依赖内部的源码行信息可能不完整。

2026-12-06　CookServer 1.1 网关和账号联调

Windows x64 Release 构建了 CookServer1.1.exe、CookHttpServer1.1.exe 和 CookServerTest1.1.exe。测试使用隔离的 MySQL、Redis、NetServerManager 1.2 和 AccountServer 1.1。发布目录内的三个程序及其运行库均已逐文件核对 SHA-256。
CookServerTest 功能用例通过 88/88，并发压力通过 160/160（8 个线程）。视频测试实际解码并随机定位 12 次。
完整联调通过 33/33，覆盖注册登录、VIP 开通和到期、新设备替换旧会话、断线超过 30 秒后恢复原账号、菜单购买、创作审核、排程与社交。并发场景交错发送 80 个已鉴权业务请求和 96 次 HTTP Range 读取，校验响应内容与账号身份。媒体场景验证男女中文语音、片段缓存标识和父进程退出后 HTTP 子进程一同结束。
独立并发联调通过 9/9，覆盖慢语音期间的业务响应、双账号隔离、任务取消、媒体并发和语音执行中关闭服务。此次验证在本机隔离环境完成，跨机网关故障切换及公网真机体验仍待单独验证。

2026-11-08 当前源码批次：NOT_RUN（用户明确要求不测试）

当前构建与测试入口：依赖由本工程version脚本通过CloudRebuild准备，Windows应用由VS/MSBuild编译，其他原生平台使用本工程CMakeLists。网关测试入口及参数见src/NetGatewayTest/NetGatewayTest/NetGatewayTest.h。以下带日期的旧记录中出现的build_standalone_gateway.py、build_gateway_test_hosts.py及publish_gateway.py属于当时的工具记录，目前已删除，不能再作为执行命令；没有同名的新位置。部署仍须核对同批SDK、运行依赖、符号与摘要，并保留配置、身份和用户数据。
未构建CookServer/CookHttpServer/CookServerTest，未启动服务、MySQL、Redis或微信模拟器；没有压力、网络或真机实测结论，不沿用下面的历史通过数字作为本轮证据。
静态检查关注：投递拒收和计数、Clone工厂、回包锁范围、账号索引冲突、Redis快照原子性与版本单调、图片授权/路径/MIME、分段真实起点/取消/边界/大小预算、旧回调和缓存pin。客户端仅用微信工具自带Node的--check解析源码，不执行小程序。
后续基础库定版后需验证：首次/重复/跨段/回拖及连续拖动；页面隐藏、返回、账号切换、授权到期；磁盘满、损坏缓存、索引写入中断及LRU/TTL；图片/音频/视频混合并发；相同内容并发下载只落一份；Redis并发旧版本写及重启恢复；线程投递拒收、取消和两个进程退出；30分钟以上内存与句柄趋势。必须记录实际首帧、定位、跨段停顿、下载字节和缓存命中，不以已请求目标冒充已播放目标。
本轮静态结果：13个改动JavaScript文件通过Node --check；播放器WXML结构和事件方法对应、相对模块路径、26个C++文件的编码／换行已检查。未执行任何业务代码；这些检查不等价于C++编译或播放功能验证。

CookServer与CookServerTest统一测试文档
版本：1.29
更新日期：2026-10-26

2026-10-26 工作流结束记录：新网关接入与媒体联调
用户已明确“结束工作流”。正式源码、可复用测试、src/CookWx/network中的SDK、common/CookServer正式程序／配置／mysql.data／两个维护CMD及最新符号保留；common/CookWx保持不存在。此后不再用原工作笔记恢复或放行开发。
最终已验证：客户端308项，官方模板28／28和样式34项，真实网关及Cook双进程25项，受控CTask9项，CookServerTest功能88项及16线程800次压力，HTTP专项16项。目录JSON样本13666至7212字节；核验／排队等待没有明显改善，GUI本轮未完成、手机／Linux／微信Memory64未验证，现场早前HTTP15秒停滞的最初原因仍未证实。结束不等于这些未测项已通过。
清理状态：已完成46项清理目标，原工作流目录、本流程临时构建与诊断、CookWxTest的reports、temp和node_modules均已删除；529项保留文件的SHA256全部一致。原文中的本流程src/temp与CookWxTest/temp/reports路径仅作历史批次标识，不再是可读取的证据入口。常规依赖缓存及其他工作流未清理。
真实数据保留：服务器原始备份为src/temp/CookServer/AccountDataRepair-20261024/mysql.server-original.data；本地导入前备份为src/temp/CookServer/AccountDataRepair-20261024/import/mysql.before-import-20261024-220920-3e19111e.data。仅保留这些真实备份，账号修复目录里的探针、报告、原始SQL展开件及重复备份已回收；common/CookServer/mysql.data不删除。

最终发布文件身份（SHA256）：
CookServer1.0.exe=BC57DBCC99EF1876E1ADE4800FBB0B3B9104E110852AE3B8E580CA8055E5B190；对应PDB=91F193FE42CA0A051578FCEC7953932DD5762D9461444D3CC4328BCBF69B6D42
CookHttpServer1.0.exe=2500B27C7173D99EC74A8EED250FA975992BB0E167039362A4FE717B2853DE3A；对应PDB=94714B39F1C717840E05E4BB16C465D20CE4F960414185950A5F5C0ACC06E5C4
CookServerTest1.0.exe=B56B965430F0E43A7A8652723B05EF9D6C6B3CEA0D9C2A6D8F3959D5A9EB7503；对应PDB=F8D065282318EB9096F9508C3B04C6DC026AFD25CE2C16F9FE996082F5B8F2C0
HiRedis.dll=48672E792C543D7C46F645E5DC45EA9AEC2F4C935884DD1849EF4C748411335D；对应PDB=67A7865806873FDF34593A8E1324571E313C2B1AF906ECAF2EC5F50730E233E5
MysqlCpp.dll=4B846182E8993C300596521100439C215322DB4458B1900B6977DFA67DEA2B48；对应PDB=9A89B4E46A8B3E656A4E4CB11DD13A037F0FB578B6056D7CC48FA36EF746D277
最新符号=symbols-CookServer-20261026-performance-final.7z；SHA256=B469D0D9998ED47606328258BF8F005B1C556C9589072BEA0488B0C2C59C5491；5份PDB已与实际模块逐项核对及压缩回读。


2026-10-26 S7 性能审查、优化与最终回归
本批以初始文件清单及调用链定位热点，审查重点为菜单／我的／播放／缓存／调度、资料存储、RPC业务分派、独立HTTP和语音生成；范围清单含151个客户端文件17901行和132个双服务文件27732行，不包含生成SDK。文件扫描不是所有函数已最优的证明，不宣称有限回归覆盖全部可能情况。
客户端308／308单元和宿主契约通过；新增970至974验证过滤分组、千条菜单只更新三个选中字段（序列化小于256字节）、重复布局20次合并一轮、资料和喜欢先展示、离页晚响应不更新。既有底部留白测试改为等待异步布局完成后仍断言146像素和左栏滚动位置，没有放宽原结果。官方WXML28、插桩WXML28、WXSS34项编译通过。
最终真实Wasm／TCP／新网关／Account／Cook双进程及隔离MySQL／Redis25项全部通过；新增服务端970验证默认完整目录与精简目录的业务字段相同，account仅不比较两次在线核验必然可能不同的serverUtc，各响应仍带有效核验时间。样本完整目录13666字节、精简7212字节，减少47.23%。兼容默认分组仍存在，精简响应明确不含重复分组。
971混合压力为4路共80次已认证账户／菜单／预计用时RPC，同时8路共96次HTTP随机范围，所有范围与独立参考字节一致且身份保持有效。基线RPC中位128.36ms／P95 150.11ms，最终123.88ms／156.20ms；最终核验和排队中位71.00ms。HTTP完成中位7.15ms至6.62ms，P95 9.42ms至9.55ms。尾延迟存在波动，后批还启动了开发工具，不能据此宣称整体网络显著提速或保证手机不卡；TCP_NODELAY单独对照也未显著改善等待，因此本批未改相关网络策略或绕过Account核验。
最终受控CTask9项通过：慢语音并行、两账号隔离、排队／运行中取消、旧代次、媒体并发及父子进程收尾；新增975覆盖64份已缓存语音计划重备、派发表回收后旧voiceId仍可fetch且同一文本只启动一次实际合成，超长文本失败记录也仍可查询。此项验证行为和复用，不宣称已经做多日内存耐久测量。
CookServerTest原生88项功能全部通过，16线程各50次共800请求全部成功；这是兼容HTTP业务回归，不冒充新版Account登录测试。最终HTTP专项16项通过，覆盖授权、GET／HEAD／304、首块边界、完整文件及Range、16客户端随机定位、取消／慢读／分片头及正常日志归档。早期合并首块超过底层32KiB上限导致socket hang up，被测试捕获；修正后所有最终批次通过，失败版没有发布。
真实GUI：原开发工具未运行，官方CLI open成功后两次截取的窗口持续空白，未取得可操作页面，故本批页面交互未完成，不以语法编译代替GUI通过。手机、Linux、Memory64未测。没有清空／过滤控制台来制造零错误。
最终发布仅两个已测EXE及最新符号，5份PDB与部署模块GUID／Age匹配，7z极限压缩回读一致，保留的Test／DLL／INI／mysql.data／导入导出脚本13项SHA不变，源码network的13项SDK保持原字节。依赖目录2531项尺寸／mtime快照未变。没有启动common正式服务或更改正式数据。
复现入口：CookWxTest/selfcheck/run.js；CookWxTest/scripts/compile.js；gateway_v3_smoke.js --bin=<已准备候选> --output=<新的独占目录> --http-video --performance --reliability；受控任务单独--threading；CookServerTest/CookServerTest/legacy_regression_test.js --bin=<候选> --output=<新目录>；video_http_test.js <CookHttpServer1.0.exe>。COOK_PERF_BASELINE=1仅供旧版本测量，最终批次必须清除此变量。复用预编码素材的批次只验证采用／播放和失败恢复，不声称重新测过首次编码时间。
证据统一归src/temp/CookPerformanceReview-20261026：baseline-r2／baseline-nodelay／optimized的对照或失败、release-integration／release-threads／release-native、release-http.log、client-selfcheck.log、wechat-compile.log、build-result.json、release-tests.json、publication-final/release-audit.json和final-summary.json。GUI两次空白截图在前批startup-followup/s7-*-window.png，未删除用户旧现场日志。


2026-10-26 common/CookWx重复副本清理
删除的仅为六项与src/CookWx/network逐字相同的JS／Wasm；生产小程序从项目内network加载，服务器及其发布文件未改。prepare_network.py只更新源码SDK目录，实际文件系统回归3项通过：成功准备不创建common/CookWx、安装失败恢复原目录、回滚失败保留原始备份。以上为准备工具定向验证，不冒充微信GUI或手机回归；此前保留common副本的日期记录只代表历史。

2026-10-25 S5 视频失败JSON、HTTP日志归档与现场连接回归
用户提供的CookServer1.0_4408_20261025_151711.0.log共150条ERROR，75组视频失败状态MySQL1366及后续保存失败。旧程序在新用例前17项通过，坏视频响应因非法UTF-8出现URI malformed；不宣称本地再次捕获1366，其证据来自用户实际日志。修复后的最终CookServer／CookHttpServer与保留的Test、DLL，使用真实Wasm／TCP／网关／Account、隔离MySQL和Redis完成23项回归，全部通过。
新增962验证失败中文API响应及实际MySQL HEX(recordValue)严格UTF-8回读、有限重试时间和8次并发失败查询不暴露URL；963恢复本批原视频并复用既有编码输出恢复播放。该批复用已编码夹具，仅验证采用／播放及失败恢复，不是首次编码耗时测试。三个应用x64 Release构建成功，2531项既有私有SDK的尺寸／mtime快照一致。
最终HTTP专项15项通过，覆盖GET／HEAD／各类Range／条件请求／授权／音频、16客户端随机定位、取消及阻塞连接不影响正常读取、分片请求头背压恢复和受控停止；新增964直接运行独立HTTP进程，验证Path为空时活动日志在EXE同级，正常停止后该目录无活动.0.log、归档日志含END且位于CookHttpServer1.0_log，资源根不生成data/logs。组合回归957另验证Cook主进程受控停止后双进程退出及日志归档。强制结束测试数据库进程只记清理，不计正常关闭验证。
两份远端HTTP日志只读核对：3704有END；4216包含现场，22:02:40 peer165 idle close发送0字节、queued=0、writing=0、idleMs=15001，与GUI Network的失败Range 0B／15.02秒Stalled吻合；随后peer168发送301190字节，对应另一次206。客户端95次业务请求全部成功，最大866ms；附件INFO不包含原生HTTP红色错误。真实GUI快速定位／换视频探针没有复现新的同类错误，保留旧红色记录，不屏蔽、不清空控制台。不能据此认定播放问题已全部修复，亦未证明最初停滞是哪一端造成；手机未验证。
只发布两个已测EXE，保护13项文件SHA不变，五份PDB与实际部署模块GUID／Age匹配，压缩回读一致，仅保留最新symbols-CookServer-20261025-http-log.7z。原始正式MySQL、Redis、资源未改，common/CookWx未复制业务代码。CookWx生产文件和本轮前冻结的13个SDK摘要一致。
重跑入口：CookWxTest/scripts/gateway_v3_smoke.js --bin=<已准备隔离候选目录> --output=<新的独占目录> --http-video --reliability；HTTP专项node CookServerTest/CookServerTest/video_http_test.js <CookHttpServer1.0.exe>。预编码夹具如复用，按脚本COOK_TEST_PREPARED_MEDIA明确登记，不冒充本次转码结果。
证据：src/temp/CookPlaybackReliability-20261025/http-empty-response下baseline.log、baseline/result.json、verified-http-log.log、verified-http-log/result.json、http-log-location.log、build-result.json、publication-http-log/release-audit.json；HTTP专项报告在src/CookWxTest/temp/video-http-1792940792940-16364/report.json。GUI／探针保留在同批startup-followup的reported-2203-*，远端原始三份日志仍保留common/CookServer，未删除用户现场。

2026-10-25 S3验证结果
Windows x64 Release三工程构建通过，无编译警告，依赖SDK未变。冻结候选src/temp/CookPlaybackReliability-20261025/verified-bin；客户端286/286自检、官方WXML28/28、插桩WXML28/28、WXSS34项编译通过。真实新网关/Account/Cook双进程组合25组、线程控制8组、CookServerTest88项业务+16线程各50次共800请求通过；独立HTTP14组通过。
新增950-961覆盖语音断流/过期地址/并发缓存、tabBar导航、缓存清理范围、页面恢复与诊断、排程/小图/账户并发、HTTP无进展断开和双进程日志归档。故障注入与正常路径分别记录；未删除或屏蔽真实错误。6轮排程/账户/小图并发约177-234ms，排程业务0-1ms、核验/排队60-66ms；封面13586字节。实际46389264字节视频编码结果8905393字节（约减少80.8%），这些均是本机隔离环境，不代表手机或4Mbps公网验收。
界面自动化已尝试：官方CLI auto成功，但App.enableLog在10秒超时，未能读取/操作真实页面或核查其红黄日志；记未验证，不计通过。Linux、真机和Windows桌面点击关闭仍未测。正式GUI入口会采集console的error/warn/warning和异常，出现即不通过，不再只看app崩溃。
原始证据：src/temp/CookPlaybackReliability-20261025下release-integration/result.json、threading-final/result.json、native-final/result.json、http-protocol.log、selfcheck-current.log、wx-compile-final.log、wechat-2.log；发布前核对三EXE身份及匹配PDB。原mysql.data、MySQL/Redis/资源未迁移或清空。首次准备遇到账号EXE文件名、并行测试锁和读取链接中的文件，均在产品启动前由夹具拒绝；已更正名称、按独占顺序执行并冻结候选，不把这些准备失败当产品通过。

2026-10-24 用户服务器mysql.data核验与新数据恢复
原始服务器归档通过格式／长度／SHA256检查，数据为account_server、cook_server和mysql三库；本机原库先自动备份，再导入用户文件。认证库6个UID全部保留；Cook快照13份资料未删除。原数据中两账号都存在、启用且原密码正确，Cook业务角色分别为qmzdc超级管理员、xylsxyls管理员。
原生核验使用临时工具编译未修改的Account数据库实现，独立测试产品号2147483646；两账号错误密码均拒绝，正确密码的登录／状态／退出均通过，测试产品会话已清除。仅qmzdc按原服务逻辑从120000升级至600000次密码成本，不改密码或UID；其他五个认证行、真实会话／权益、Cook快照和视频优化数据逐项比对未变化。最终整库归档已导出并恢复到另一独占MySQL实例。
真实链路两批各5项通过：原服务器数据和新导出数据分别经生产双Wasm、TCP／TLS测试网关、正式AccountServer及CookServer，验证两账号登录、受保护资料、正确角色，并验证隔离复制的一条官方视频仍归qmzdc且在创作可见。使用独占数据库／端口／资源副本；并未验证全部服务器媒体文件。服务各自加载匹配运行库，未把版本不同的MysqlCpp.dll强行混装。两批后端均收尾；测试Redis／MySQL使用终止退出，不作优雅停机结论。
客户端显示修复自检279／279通过，微信官方编译器WXML27、插桩WXML27、WXSS33通过；这不是GUI／手机画面验收。没有复现用户远端失败、没有取得远端错误日志或Redis快照，不能断定其根因；已向用户询问具体错误提示。
证据根src/temp/CookServer/AccountDataRepair-20261024，含原始归档、本地库导入前备份、identity-audit.json、native-account-verification.json、network-original/result.json、network-repaired/result.json、selfcheck.log、wx-compile.log及final-summary.json。临时核验工具最初VS命令引号、网络夹具截取和编译命令引号失败后修正；失败保留，不计通过。common的EXE／DLL／INI和Account实现均未因此修改。

2026-10-24 业务进程运行时导出
范围：源PS1仅把业务进程拦截限定为Import，Export允许进程继续运行；不自动停服务，不改整库读锁／校验／导入前备份逻辑，重新发布两份内嵌载荷CMD。
实际结果：隔离MySQL 5.6实例11项通过，测试端口非3306、全新data目录；持续事务写入期间真实mysqldump生成mysql.data，系统库／业务库、大小和SHA256完整，转账两行合计保持一致，导出后写入继续。本批完成56次写入提交；模拟运行中CookServer／AccountServer的进程枚举，Import在任何数据操作前明确拒绝，源表不变。进程枚举为受控夹具，不冒充两个真实业务进程的并发压力或生产备份性能。
首批夹具遗漏进程级执行策略导致PS1未运行，不算通过；修正为与正式CMD一致的Bypass后另建实例通过。测试MySQL已通过mysqladmin正常关闭；正式数据库／Redis／媒体未操作。证据src/temp/CookServer/MySqlOnlineExport-20261024/run-2/verification.json；publication.json记录两份发布脚本摘要及EXE／DLL／INI／符号未变。

2026-10-24 MySQL双击入口恢复与发布
本轮恢复的是部署维护入口，不重编三个EXE，不恢复已删除的独立Python生成器或整库搬运测试。生成逻辑合入现有发布器，源码PowerShell载荷保持原字节；两份CMD已发布common/CookServer。
实际验证：8项真实CMD包装检查通过，使用无数据库操作的受控载荷，覆盖Export／Import、成功／非零退出码，以及普通／中文空格与&、!、%特殊路径。两份正式载荷与源PS1内容一致，CRLF／ASCII和无尾空白检查通过，PowerShell解析通过；未来发布的Cook分支已登记生成、复制及摘要记录。
本次没有运行真实导出、清空或导入，不把包装验证当作数据库恢复通过；正式MySQL／Redis、CookServerRes均未操作。现有EXE／DLL／INI／符号及PS1源码SHA256保持，证据src/temp/CookServer/MySqlTransferRestore-20261024/verification.json。

2026-10-24 维护包装清理
范围：删除生成MySQL导入导出CMD的Python包装及对应整库搬运测试，移除两个VS工程及filters的四处None登记；保留原9个JS联调文件和PowerShell维护功能，仅修正后者的过时注释。
实际验证：38项结构与文件身份检查通过，四个工程/XML文件可解析、删除引用清零；PowerShell仅解析语法并通过，没有执行导入导出。9个JS、common中三个EXE、八个DLL及INI的SHA256均未变化。证据：src/temp/CookScriptCleanup-20261024/mysql-tool-cleanup/verification.json。此次没有C++代码变更，无需重新编译发布程序；不复用旧业务测试结果作为本次执行结果。

2026-10-24 S2最终发布结果
状态：客户端/服务端接入与业务复核已完成，原生发布完成；官方模拟器页面调用超时，人工/手机体验未验收，不能说全部页面已测。工作流未收到独立结束指令，保留笔记与本批临时证据，未执行结束清理。
最终末批：src/temp/CookScriptCleanup-20261024/s2-release-integration/result.json，27/27通过；http-lease-release.log对应14组通过。最终三EXE及运行DLL与该候选逐项SHA一致，产品及两项包装DLL符号GUID/Age匹配且压缩回读一致。原生88项/800请求、客户端275项、Memory64定向13项、官方语法编译及SDK回滚2项结果见本节后的验收摘要；不跨宿主冒充GUI/手机通过。
媒体混合负载32个Range的本机耗时中位数约64.68ms，P95约67.17ms；这些是回环HTTP读取样本，不是手机seek或4Mbps带宽下的结果。
发布程序：common/CookServer，CookServer自动拉起/回收CookHttpServer。没有直接启动发布目录的CookServer，以免它读取正式MySQL/Redis和资源；实际启动验证使用隔离配置及复制后同SHA程序。正式CookServer.ini前后SHA256=37830284080251C94057711191BEC45FD4B715F7C2449FAEAAA3C0567D568CEE，正式数据库/Redis/CookServerRes没有修改。
小程序入口：src/CookWx；common/CookWx仅NetWork六项配套SDK。缺SDK可先运行prepare_network.py，已发布的32位JS/Wasm与公共include/lib摘要一致。真实Memory64不自动切换，微信/手机支持仍未测。
部署仍需已运行、已配置的新版NetServerManager和AccountServer；这两个独立公共服务不夹带到CookServer目录。本次未修改Account业务/SQL/正式配置或重新发布AccountServer；其六处构建入口仅适应通用准备工具迁移。
最新符号：common\CookServer\symbols-CookServer-20261024-cook-account-media.tar.xz SHA256=9A2F9A6602E90E3A2F9A1395586C77BCF7111CCD7B8C228A12C1CCFB0E9459A2
只保留这一份符号；旧符号和third-party-sources两种归档已从common移除，原始供应商包留tools。独立notice已删除，完整文本并入CookServer开发文档。保留MysqlCpp.dll及五项FFmpeg DLL的实际依赖理由见开发文档，不把导入库当静态库。
最终运行文件身份：
CookServer1.0.exe SHA256=B239453ED670E588CA979DBBAD4C6472B2A2C7EB2C32E710ADD9E75C34A94FBD
CookHttpServer1.0.exe SHA256=C5953BDF5293E11C0AB12E15BB9D0D29D60CA9954B3166D4C250BA25D7277330
CookServerTest1.0.exe SHA256=DA25697A2EB60A7E985FCA2868C99D3379860FBD781A89980A482A2797738DEC
HiRedis.dll SHA256=48672E792C543D7C46F645E5DC45EA9AEC2F4C935884DD1849EF4C748411335D
MysqlCpp.dll SHA256=4B846182E8993C300596521100439C215322DB4458B1900B6977DFA67DEA2B48
libmysql.dll SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
avcodec-60.dll SHA256=3CE5E0776F12DD425112B4D8DC376863CE5D342939EEE9E1AA66EEEB5104E153
avformat-60.dll SHA256=8A27462643502FD7CFC6D9C243A56AA560C6731638890757314870A0E5F2F0DA
avutil-58.dll SHA256=565020069D76BEB899AD568B6107019BE46C7A5A9B3D806F75AF8C53566A7F0A
swresample-4.dll SHA256=17A30872DC6E60C086A6BD59C48A9092AC4B37BBF1C5853CF2B34FF3C38CEC10
swscale-7.dll SHA256=756A2205A672C861AF7AF7683F1C60C2FD61390D1BC1CEE6BA6D429508309F24

2026-10-24 S2验收（以下为本轮有效证据；取代旧C5等待和A07受阻结论）
范围：Windows x64 Release /MT，VS2013/v120，真实AccountServer公共交付、NetPeer/Account双Wasm、TCP/TLS v3网关、CookServer和独立CookHttpServer，隔离MySQL5.6/Redis7.4。未覆盖正式数据库/配置，没有向服务器部署。
1. 三项目VS构建成功，version不被VS隐式调用，2531项私有SDK数量/大小/mtime未改变。最终构建见src/temp/CookScriptCleanup-20261024/build-result.json和三个build.log。
2. CookWx自检275/275通过（selfcheck-final.log）；Memory64定向13/13通过（wasm64-s2.log）；官方编译器WXML27、插桩WXML27、WXSS33通过（wx-compile-final.log）。自检是平台契约证据，不是GUI/手机画面证据。
3. 原生CookServerTest最终功能88/88、未执行0，含菜单/购买、头像/社交、创作/审核及竞争、历史差量/5菜3次、步骤结构/个人用时和媒体边界。16线程各50次共800请求全部成功；源报告s2-final-native/CookServerTest-stress.txt。该批显式使用HTTP兼容诊断宿主，不冒充统一账号链路；当前语音按实际系统能力选择，不以缺男声/关闭语音冒充已测。
4. 真实网关组合最终27组通过：账号注册/登录/资料、并发Account与Cook使用同一Sender、菜单加入/幂等购买、简介隐私、草稿保存与独立提交/旧版本拒绝、实际灶台顺序/准备、互关私信、VIP数学题履约/幂等/取消/到期、换机/重连、视频/音频及父异常退出子进程收敛。见s2-final-integration/result.json；最后两项租约边界修正已在s2-release-integration末批27组和http-lease-release14组复验通过，发布清单SHA与该候选一致。
5. 首次后台省流实际执行：s2-gateway-2/result.json，原片46389264字节，播放文件20077553字节，首次约164821毫秒；其后相同内容文件复用。末批复用的是此隔离素材的已验证成品，明确不作为首次编码性能。原片没有覆盖，处理记录存测试MySQL，INI无运行写回。
6. 真实HTTP媒体14组通过，含完整/单Range/溢出/后缀、HEAD/ETag/If-Range/304、路径与音视频类型隔离、记录UID/产品/会话/签发者/资源/文件版本/期限及VIP边界、16客户端160次随机定位读取、取消/慢头/端口冲突/停止。见http-lease-final.log对应report.json；本地受控记录夹具不冒充Account签发，真实签发在上一条组合中单独验证。
7. 真实组合媒体压力：8路HTTP读取与5类“我的”/菜谱网关查询同时进行，4批32个Range共16777216字节，全部206且身份保持在线；仅本机回环负载，不是4Mbps公网保证。语音实际男女声由HTTP进程合成、HTTP下载、再次播报复用本地缓存，见组合voice-events.json，不以HTTP200替代实际手机声音验证。
8. 实际静默网络丢输入：s2-gateway-business-5/result.json，真实C++心跳断开，超过框架30秒恢复窗口后外层空闲恢复并重新取得同UID的Account证明，全程约57525毫秒；未以业务重放恢复。客户端取消、旧代次、背压另由自检和组合用例核验。
9. SDK准备2个文件系统故障注入用例通过：安装中途失败恢复两个原目录；恢复本身失败保留原适配代码备份而不删除。真实SDK另按哈希/ABI/配置校验并同步。final-verification.json记录250项项目/依赖/SDK字节/格式/CLI检查通过。--help及未知参数立即退出，不再误连默认服务器。
失败和修正：早批3个客户端失败来自测试引用旧Account桥/旧构建顺序；旧HTTP预启动立即停止曾取消编码，网关批已直接启动业务宿主；HTTP夹具最初未用CSystem标准正斜杠路径，修正后14组通过。新增业务夹具最初重复使用同一临时草稿ID、选中关注通知而非chat消息，以及旧恢复测试依赖已移除JS内部字段，均修正为实际契约后重验。早批失败报告保留，不累加为最终通过数。
GUI明确受阻：官方CLI入口最初错误地用测试Node，改用开发者工具随包Node后成功连接官方自动化端口；App.enableLog超时，关闭可选日志后App.callFunction仍超时（s2-wechat-media-observe）。因此本轮没有实际页面渲染、手机视频拖动或手机声音通过证据；不改成模拟成功，不请求用户重复提供密码。真实手机、公网4Mbps、HTTPS/合法域名、Linux及微信Memory64运行均未测。
资源峰值：本轮记录了HTTP字节/延迟、后台编码时间及原生压力耗时；未采集完整CPU/内存/句柄峰值，不将局部观察写为峰值结果。网络通用多节点能力以NetWorkTest证据为准，本轮Cook批主要是单网关实际业务。
复跑入口：src/CookWxTest/scripts/gateway_v3_smoke.js（真实双Wasm/账号/业务）；src/CookServerTest/CookServerTest/legacy_regression_test.js（88项和压力）；同目录video_http_test.js（真实媒体进程/受控租约协议）；src/CookWxTest/selfcheck/run.js、scripts/compile.js和scripts/test_prepare_network.py。所有环境使用独立端口/新库，不指向生产配置。
发布规则：common/CookServer三EXE/必要DLL和一份最新匹配符号，第三方源码不复制；notice完整文本并入开发文档。CookWx正式项目在src，common只NetWork六SDK文件。最终发布SHA/PDB匹配和符号回读以release-final/release.json为准。

2026-10-24 目录迁移定向验证（非完整业务批次）
范围：本轮移出已有脚本、并回VS/CMake设置和同步调用；完整Account接入仍停C5，未恢复正式测试或发布。
实际结果：CookHttpServer、CookServer、CookServerTest三个v120 x64 Release工程分别Build退出0；输出在src/temp/CookScriptCleanup-20261024/bin。构建前后2531个私有SDK文件的大小/修改时间完全一致，日志未出现依赖工程编译。CookServer保留原有C4351警告，本轮没有改其C++源码。
迁移校验71项通过，含原逻辑/源文件保留、相对模块依赖、Python解析、shell语法、VS登记和真实生成的两个MySQL维护CMD载荷；JS语法11个入口通过。新位置共享准备器以隔离输出实际编译CDump通过，共享发布器仅验证CLI入口；没有执行发布。
真实HTTP：node src/CookServerTest/CookServerTest/video_http_test.js src/temp/CookScriptCleanup-20261024/bin/CookHttpServer1.0.exe --authorization-unavailable，9组通过，包含能力缺失、GET/HEAD/Range/条件/音频拒绝、并发、监听冲突、父通道及关闭；只证明拒绝与生命周期，不是媒体播放通过。
开发期误探测记录：旧CookServerTest不支持--help且忽略未知参数，探测实际进入默认回环127.0.0.1:5207的业务用例，输出1至10失败后已终止本轮独占进程11716；随后检查该端口未监听。此运行属于无后端的误启动，不计为本次业务回归或通过证据，未继续默认压力。后续不得以--help探测该旧程序。
未测：完整注册/登录/VIP/菜谱/压力、Linux及其他CMake平台、微信GUI/真机、真实MySQL导入导出和Redis修复。本轮不修改common程序、正式配置或部署数据。证据为src/temp/CookScriptCleanup-20261024/build-result.json、verification.json及各构建日志；HTTP报告在src/CookWxTest/temp/video-http-1792773687272-2504/report.json。
Account构建引用6处待授权；CookServerTest/scripts已删除，CookServer/scripts暂仅保留两个账号构建依赖文件，待引用迁移后删除。

2026-10-23 S1开发期结果与C5交接（当前有效，非正式批次）
用户原文：需求已全部确认无误。目前Account这块还没有完全开发好，C2-4 C6-7免口令，你先做到C5，然后我等Account这块都做好了之后让你再接着做
当前只完成非Account接入部分，停在C5等待；不进入C6、不发布common产品、不结束/清理工作流。完整Account身份、权益及媒体授权仍受阻，未用测试放行器替代。
当前候选：src/temp/CookGatewayIntegration-20261023/bin三程序及匹配DLL/PDB；trial/project、trial/project64为当前源代码+配套SDK。trial/C5试运行说明.txt和verification.json记录身份与限制，项目回环端口来自本轮隔离网关，服务现已停止。
构建：VS2013/v120 Windows x64 Release三个项目分别Rebuild退出0。2531个私有SDK文件前后数量、大小、修改时间不变，证明本批VS没有生成依赖；新700/708另核对version选Account+NetPeer、非法ABI拒绝及缺SDK时三个项目明确失败。保留已有警告，不声称零警告。Debug/Win32/Linux未作为本批运行通过。
最终设施自检：src/CookWxTest/reports/selfcheck-2026-10-22T18-22-34-689Z-18884/report.json，实际272/272 PASS、FAIL/CANCEL/SKIP为0，Node24.0.0。700至708均已执行通过。另对Memory64实际SDK执行对应ABI及新增接入检查13/13，报告src/temp/CookGatewayIntegration-20261023/wasm64-final.tap。Account ABI/可控结果不代表AccountServer登录或VIP验收。
最终真实网关：transport-final32/result.json和transport-final64/result.json，各6组PASS（720至725），均为实际生成NetPeer+独立Account模块、真实TCP/TLS/ProcessWork、CookServer/CookHttpServer及独占MySQL/Redis。公开health到达真实业务Task、两客户端各8个同时读、取消/唯一结果、缺账号时保护业务失败、停止与重启服务换代、父异常退出收敛媒体均通过；两ABI分别执行，不把Node当微信GUI/手机。未启动AccountServer，不含登录或媒体正向。
最终HTTP：src/CookWxTest/temp/video-http-1792693692251-31736/report.json，显式--authorization-unavailable模式9组PASS。包含无父通道拒绝、745监听冲突、740 ready授权0、741 GET/HEAD/Range 503零正文、742条件和重试不绕过、743音频拒绝、744非法/过期/越界、746有限16请求并发和头分片/慢头回收、747停止0且监听关闭。748的诊断随真实网关720核对，报告scope/Account NOT_RUN/媒体BLOCKED另在交接审核中核对，不另凑执行数。原授权成功/播放用例保留，Account交付前BLOCKED；没有将旧预期206失败改成视频成功。
官方编译器：WXML27、插桩WXML27、WXSS33，均通过；wx-compile.log记录真实入口，仅语法，不代替GUI/触控/音视频。
收尾：最后本轮拥有路径的进程检查为0，process-cleanup-check.json；保留隔离数据/原始报告供后续复核，不删其他流程资料，不停止共享网关或正式数据库。
程序身份：CookServer1.0.exe SHA256=50CAFD43815B0E10BD2B1646E5D8FA5BE71A9AA827153A2633AC8B776AC469CB；CookHttpServer1.0.exe=D76784DA169B931DBAAF8BB9F8AFEE7A6517F4E4163ABF3931FD01D00B175AD7；CookServerTest1.0.exe=738144B5501221DCBBD4F16CAD07744EC2BE741D00E40C332E77128D365594A6。两个最终网关报告实际服务/媒体哈希与候选相同；依赖、产品PDB、SDK配套及15个本轮源文件的完整哈希在verification.json。
失败历史：初次新增上层反例702/704检出旧代次误消费与旧连接成功问题，705旧实现超时；修复后通过。第一次现有设施自检266/269，三项源于组装WinError5并缓存失败路径；修复唯一目录/缓存后另一批261/262仍遇目录rename WinError5，说明不能将根因确定为PID复用。补有界Windows目录提交及永久失败反例后最终272/272。具体短时占用/权限来源未知，不凭重跑称已定位系统根因。首次原生Build缺Cook头文件失败，按既有version补齐私有SDK后通过；未以旧公共SDK绕过。原始失败报告保留。
后续必须：用户通知Account就绪后核对服务/SDK/公开委托契约，补当前真实登录/VIP、菜单/购买/创作审核/上传的完整业务联调，以及媒体逐新请求授权、撤权/断通知、实际微信视频/语音。正式全量/容量压力、手机/公网HTTPS/微信Memory64/Linux均未执行；Account A07、域名证书及真实环境缺口不由上述结果消除。C5尚未放行，免C6不越过用户当前等待边界。

2026-10-23 新网关与独立HTTP开发期验证（S1，用例说明；实际结果见上方）
用户确认C1并明确只推进到C5，Account未完成；本轮不进入C6正式批次、不发布。当前二进制缺真实授权器，现有video_http_test.js正向第二组基线收到503而预期206，真实失败保留，不改成播放通过。新增显式--authorization-unavailable模式，仅验收生产缺权威时拒绝和生命周期，原正向套件完整保留。
740 READY能力（瞬时）：无父通道启动失败；合法父进程启动的ready必须是版本1/授权0，不能冒充具备Account能力。
741 新请求（瞬时）：有效本地描述下GET/HEAD/Range各返回503、零正文、no-store，不返回ETag/304或媒体字节。
742 条件与重试（瞬时）：If-None-Match、If-Range、旧能力URL的新连接/重试仍503，不能因可命中条件而绕过核验。
743 音频（瞬时）：合法WAV/MP3新请求同样503；类型或后缀不符404，不通过CookServer复制音频正文。
744 无效请求（瞬时）：未知/路径穿越/资源越界404，票据已过期403，非法方法405，不能泄露本地文件。
745 监听冲突（瞬时）：第二个媒体进程同端口失败退出，无ready，不影响原进程仍明确503。
746 有限并发与慢请求（瞬时）：16个有效请求全部503零正文，头分片/取消/慢读不阻塞其他请求；按配置空闲期限回收，不冒充实际媒体带宽压力。
747 正常停止（瞬时）：本批stop文件使子进程退出0且监听关闭；异常时报告真实失败，finally只收尾本批进程并等待退出。
748 诊断与报告（瞬时）：实际生产日志明确授权不可用；报告区分本套拒绝验证通过、正向媒体BLOCKED和Account NOT_RUN，不与旧13项媒体通过混记。
真实网关720至725及SDK/适配700至705见common/CookWx/测试文档.txt；使用候选CookServer/CookHttpServer/CookServerTest及匹配运行依赖，Windows x64 Release v120。HTTP Protocol.cpp关闭main的44项既有探针可在隔离目标执行，200/206/304是可控核验器的协议边界结果，不是生产Account放行证据。

2026-10-19 按用户要求移除FFmpeg PDB：tools/ffmpeg的20份及私有SDK内10份副本已删除；version不再检查/复制FFmpeg PDB，重新准备依赖会清理本SDK内的旧副本。发布仅对Cook使用的五个FFmpeg DLL免除PDB要求，在报告中明确pdbMatched=false、pdbOmittedByPolicy=true及omittedVendorPdb；产品/HiRedis符号校验仍保留。删除后完整version_release.sh及version_debug.sh通过；无FFmpeg PDB的十模块发布审计通过，并验证缺少CookServer自身PDB时仍拒绝发布。common符号包已移除五份FFmpeg PDB，仅保留四份产品/HiRedis PDB；完整性、解压逐文件SHA256及剩余模块PDB身份检查通过。当前符号包为symbols-CookServer-20261019-no-ffmpeg-pdb.7z，SHA256=1C73484E7ECA29DC3B1DC716B3F02C39FA94DC7E2E01D04FA87B7FCDE677BDFE。EXE、DLL、INI及源码材料包均未变化，不重新跑业务/微信/真机测试。下文此前九份符号及保留FFmpeg PDB的表述为历史记录，以本条为准。
2026-10-19 FFmpeg历史变更复核：129个Windows公开头与HEAD比较，忽略BOM和换行后无内容差异；现全部恢复到Git历史checkout格式。20个动态导入LIB逐成员比较，差异仅归档/COFF时间戳，均已恢复历史字节；二者Git差异已清空。使用恢复后的公开头和导入库，在VS2013下分别编译x86/x64探针，实际加载历史及当前MT/MD共8组DLL；同为6.1.6，历史四组AAC和libopenh264编码器均不存在，当前四组均可找到。因此保留当前DLL及其匹配PDB；PDB用于崩溃定位，不作为运行时加载项。源码包、目录精简、历史静态LIB删除沿用既有整理结果，未混合新旧运行DLL。本次仅还原无功能变化的头/导入库，没有重新生成或发布产品，common现有EXE、DLL、INI和归档哈希均未变；未重复执行88项服务回归或微信/真机测试。临时探针和报告归档摘要后定向删除。
2026-10-19后续源码包整理：当前Mbed TLS唯一源包为mbedtls-3.6.7-source.tar.xz，4228292字节，SHA256=0AEBFA471916B350B53CBA1CEA4E3E6E5442FA5259DE54CDF178FC233CB50A4B；2022个原文件字节一致，另合入3份Wasm配置资料，去掉临时标记。发布脚本白名单同步新名。既有common/third-party-sources.7z仍为下文原生SDK发布时的历史材料，未重打，其原包及哈希记录保留；服务EXE/DLL、符号、INI未替换，也未重跑下文业务回归。详细逐成员证明见网关测试文档本轮目录整理批次。

版本：1.16（不保留FFmpeg PDB）
更新日期：2026-10-19
范围：移除tools/CookVideoCodec和业务专用编解码构建脚本，归并到tools/ffmpeg、tools/openh264、tools/mbedtls。平台头、MT/MD库、源码、许可证和重建说明按仓库布局组织。FFmpeg使用LGPL共享库，OpenH264以BSD静态库编入avcodec，mbedTLS选择Apache-2.0并以静态SDK供网络封装使用。未修改Account相关源码、正式INI或正式资源/数据库。
第三方构建：VS2013/v120实际完成FFmpeg和OpenH264的Windows32/64位×MT/MD四种Release组合，以及mbedTLS的32/64位×MT/MD×Release/Debug八种组合。Windows静态库实际命名static32/static64，Debug追加d；动态DLL/导入LIB不使用静态后缀。第三方根目录现仅include、lib、LICENSE和一个源码包，删除自写编译/准备脚本、README和散落配置；SDK公共头和72个库/符号文件保持原字节。FFmpeg源码包含实际BOM修改、补丁和四组编译参数，Mbed TLS源码包保留实际SDK配置及模块清单；不保留自写构建脚本。
组合验证：16个实际链接/运行组合全部通过。FFmpeg四组逐一加载五个DLL，检查真实license/configuration接口为LGPL 2.1 or later、shared且无GPL/nonfree，并确认OpenH264和AAC编码器；OpenH264四组核对版本并创建/销毁真实编码器和解码器；mbedTLS八组校验独立SHA256已知向量及TLS结构创建/配置/释放。不是将MT库复制改名为MD，也不是将导入库改名冒充静态库。
网络回归：用新SDK复用NetWorkTest现有10至16号实际TLS用例，握手及认证关闭、错误证书、篡改、重放、截断/超时、C入口/熵失败和1MiB有界传输7/7通过。NetInterface现有条件main的目录/缓存、压缩和有界持久文件批处理自测通过。TLS配置正文保持原能力，兼容头转向通用SDK配置；本轮未跑完整Account/网关集群端到端。
构建验证：先执行Release、Debug version准备依赖，再仅传Configuration和Platform，三个应用逐一x64 Rebuild六次及统一sln Build两次均通过。SDK全部3696个文件大小/修改时间及LIB/DLL/生成属性SHA256前后不变，另外两个应用EXE未被单工程构建改动；缺SDK的六次反例均明确报错提示version且未创建SDK。VS没有自动编译第三方或仓库依赖。已存在的编译警告保留，不声称零警告。
服务回归：实际候选EXE与common保留的HiRedis.dll/libmysql.dll、新MT FFmpeg DLL，在全新隔离MySQL/Redis和普通Windows用户环境运行CookServerTest，功能88/88、8线程×20次并发160/160通过，包含真实SAPI女声及可用Kangkang男声。初次启动发现隔离Test目录仅复制EXE会缺少新动态库，已修正CookWxTest/lib/environment.js复制本批同版本DLL后完整重测通过。
媒体回归：独立HTTP13/13通过，包含16客户端160次随机Range、音频、取消/背压及停止；Release和Debug各完成12次随机定位与完整音轨解码，均通过。解码音频23416832字节，视频duration100ns=1327480050，音频audioEnd100ns=1327484807；素材只读，不修改C:\CookServerRes。
发布：common/CookServer更新三个Release EXE，新增五个同批FFmpeg DLL并保留原HiRedis/libmysql字节。十个二进制导入和对应九个PDB身份、符号包解压回读及私钥边界检查通过；媒体EXE仍只依赖系统DLL。third-party-sources.7z仅含三个源码包及三个LICENSE，共六项，逐文件解压回读与开发目录一致。服务器应整体复制此目录，不能只替换EXE；没有新增INI项或数据迁移。
目录精简复核：440个公共头/库/符号文件逐一SHA256不变；FFmpeg源码8172项及Mbed TLS源码2019项与实际构建源逐文件相同。源码解压、重复执行不重写、拒绝已改源码和拒绝损坏压缩包四项通过；独立原生Mbed TLS依赖准备Release/Debug通过。删除tools脚本后，再次执行完整version_release.sh及version_debug.sh均通过，六个产品EXE未改变；没有因此重复运行上面的88项回归。源码材料发布先打包/解压比对全部六项，再原子替换common归档；三个EXE、七个DLL、INI和当前符号包SHA256均保持不变。
此前源码归档（匹配当时common源包）：ffmpeg-6.1.6-source.tar.xz SHA256=C461451886D3775DC59B2E143CEE9D06D6A2D734335171D5E6CDC3C33E4EC92D；mbedtls-3.6.7-source.tar.bz2 SHA256=7876D39C48F2A60CE2BF2C08CAE232D6C8283238D3C0D90F452C511906B1278A。两个源码包内仅追加匹配配置/参数及原始补丁资料，不保留自写编译脚本或README；OpenH264保持上游原包。
边界：Linux目录提供平台公共头及可移植源码；本轮没有实编Linux/CMake/Emscripten或其他手机ABI，没有执行微信GUI/真机测试。业务播放、用户资料和数据库协议不因目录整理改变。
CookServer1.0.exe 7129088 bytes SHA256=D17055711FECFB904FBEC1EA239156EA1B4DD39851B2A45E35CBE3AA60C02A17
CookHttpServer1.0.exe 1126400 bytes SHA256=13618CBCC724E8973BD2A53AA69E5813B26F434D3BFA5F8F070D487DD6A4118E
CookServerTest1.0.exe 1240576 bytes SHA256=99C368F92012BE573E9E42C8EDD9B330AFE22F75B307545930475150D3E39D82
HiRedis.dll 579584 bytes SHA256=457A8DA690AE77DDDE950A5FC2FDAB67BBFFDBD490E1E43B992EDF570E290898
libmysql.dll 4720128 bytes SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
avcodec-60.dll 3437568 bytes SHA256=3CE5E0776F12DD425112B4D8DC376863CE5D342939EEE9E1AA66EEEB5104E153
avformat-60.dll 1056256 bytes SHA256=8A27462643502FD7CFC6D9C243A56AA560C6731638890757314870A0E5F2F0DA
avutil-58.dll 970752 bytes SHA256=565020069D76BEB899AD568B6107019BE46C7A5A9B3D806F75AF8C53566A7F0A
swresample-4.dll 246272 bytes SHA256=17A30872DC6E60C086A6BD59C48A9092AC4B37BBF1C5853CF2B34FF3C38CEC10
swscale-7.dll 667136 bytes SHA256=756A2205A672C861AF7AF7683F1C60C2FD61390D1BC1CEE6BA6D429508309F24
Symbols: common\CookServer\symbols-CookServer-20261019-no-ffmpeg-pdb.7z SHA256=1C73484E7ECA29DC3B1DC716B3F02C39FA94DC7E2E01D04FA87B7FCDE677BDFE
third-party-sources.7z SHA256=F59E1DC917DF5AE636C3F1B772B29C4762684E482A4CF469E53BFF2E4CC2386C
CookServer.ini SHA256=37830284080251C94057711191BEC45FD4B715F7C2449FAEAAA3C0567D568CEE
本批原始证据位于src/temp/CookVendorLayout-20261019及明确归属的CookWxTest/temp子目录；结果已汇入本节，完成后定向清理，保留准备好的依赖SDK和正常IDE中间目录。

以下为历史记录；当前库布局、动态链接政策和发布身份以上文为准。

CookServer与CookServerTest统一测试文档
版本：1.11（version准备依赖，VS仅编产品）
更新日期：2026-10-19
变更：CookServer、CookHttpServer、CookServerTest均在vcxproj直接设置StandaloneAutoPrepareDependencies=false，禁用网关应用属性中的自动依赖构建；另增加Cook专用库和运行DLL的只读缺失检查，不新增自定义props。删除CookServer到CookHttpServer的ProjectReference，生成单个工程不连带编译另一个应用。CookServerTest的Windows版version入口转调CookServer对应入口；默认x64，支持显式x64/Win32，非Windows保留原分支。
依赖准备：实际运行CookServer/version_release.sh x64及CookServerTest/version_debug.sh x64，两者均成功，只准备依赖。四个shell入口语法检查通过；本轮没有改动库、网关、Account或产品C++业务源码。
常规VS验证：MSBuild12/v120仅指定Configuration与Platform，三个工程逐一执行x64 Release及Debug的Rebuild，六次均成功；两种配置的CookServer.sln Build均成功。没有传DependenciesReady、BuildProjectReferences、ForceImportBeforeCppTargets或私有SDK路径。生成每个工程时另外两个应用EXE的时间戳未变化，日志没有执行依赖构建脚本。未用GUI点击VS，不声称Win32/Linux/CMake实编通过。
依赖不变验证：依赖准备之后，对Release/Debug SDK全部3470个文件记录大小与修改时间，对LIB、DLL和生成属性配置另核对SHA256。完成八次常规生成后逐项完全相同，无新增SDK文件；证明VS生成未重新编译依赖。仅产品和其输出目录中的运行副本生成或更新。
缺失反例：三个工程的两种配置分别用不存在的SDK根目录执行Build，六次均非零退出，明确提示先运行version；测试SDK目录未被创建，没有隐式执行Python补库。
媒体回归：独立HTTP专项13/13通过，包括16客户端160次随机Range、音频正文、背压/取消及停止。Release和Debug各执行真实素材12次非顺序定位与完整音轨解码，均通过；解码音频23416832字节，视频duration100ns=1327480050，音频audioEnd100ns=1327484807。只读正式素材，未修改外部资源。
服务回归：候选EXE搭配common原HiRedis.dll/libmysql.dll，在全新隔离MySQL/Redis下执行CookServerTest，功能87/88及8线程×20请求160/160通过。唯一失败项是受限环境中Windows SAPI返回0x80045040；同环境的common旧版男女声亦复现。随后在普通Windows用户环境用候选程序、全新隔离数据库及实际HTTP接口定向验证，女声与Kangkang男声合成、WAV下载和同请求缓存复用全部通过，WAV分别153486/161806字节。没有将这次定向复测写成一次完整88/88批次，也未修改注册表、声音包或语音代码。
发布：common/CookServer同步三个Release EXE及匹配符号；原INI、HiRedis.dll及libmysql.dll字节不变。导入模块、PDB GUID/age、符号包解压回读及私钥边界审计通过。没有新DLL、INI项、数据库迁移或资源移动，小程序界面和手机本轮未测。
CookServer1.0.exe 11463168 bytes SHA256=9D31EDA9D2C8DDC665AC7061737DB79A9B1C38D54E841BE576C8D8F6D7587C64
CookHttpServer1.0.exe 1126400 bytes SHA256=6EE2B12486AC2E9E0F5433969983FADFBFD5C5CD61DF4378B55DB4FD99EED3AF
CookServerTest1.0.exe 5612032 bytes SHA256=BD0536EEFB2FB55123F1E524D1BABFD94977E1AA335C75E3256DFF5555409C00
HiRedis.dll 579584 bytes SHA256=457A8DA690AE77DDDE950A5FC2FDAB67BBFFDBD490E1E43B992EDF570E290898
libmysql.dll 4720128 bytes SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
Symbols: common\CookServer\symbols-CookServer-20261019-version-only.7z SHA256=EFA3101DA4A40C8AFAF64AEEA7B2430508996F289E6E89E3088D967E06F66F84
INI SHA256=37830284080251C94057711191BEC45FD4B715F7C2449FAEAAA3C0567D568CEE
本批临时构建日志、隔离数据库、语音及发布审计材料位于src/temp/CookVersionOnly-20261019及五个明确归属的CookWxTest/temp子目录。必要结果已汇入本节，交付后定向清理；常规依赖SDK和IDE中间目录保留，供后续VS生成使用。

以下为历史验证记录；当前构建流程和发布身份以上文为准。

CookServer与CookServerTest统一测试文档
版本：1.10（视频编码配置写入工程）
更新日期：2026-10-19
变更：CookVideoCodec.props的PropertyGroup、ItemDefinitionGroup、CookCodecInput六库清单与CheckCookVideoCodec目标分别直接写入CookServer.vcxproj、CookServerTest.vcxproj，原Import和属性文件删除。复制前后按XML结构/属性/文本逐节点核对一致；两个工程同为三级目录，MSBuildThisFileDirectory默认路径仍指向tools/CookVideoCodec，显式根路径覆盖继续生效。CookServerTest同时导入既有私有SDK生成配置，与正常version准备的头文件、库路径及CRT一致；未新增替代配置文件。
构建：默认MSBuild12/VS工程设置、只指定Configuration及Platform，CookServer.sln（两个服务工程）和CookServerTest.vcxproj的Release|x64、Debug|x64四组均通过。Win32仅保留原条件，不声称实编；本次未改CMake和C++业务源码。
缺库检查：两个工程分别通过/t:CheckCookVideoCodec指定本批不存在的CookVideoCodecRoot，均按预期非零退出并输出Missing Cook software codec，保留原失败行为；未通过抑制错误绕过检查。
真实媒体验证：新Release和Debug测试程序分别执行--verify-playback C:\CookServerRes\video\cook_000001.mp4；各12次非顺序定位、完整音轨解码及单调时间戳检查通过。两者解码音频23416832字节，视频duration100ns=1327480050，音频audioEnd100ns=1327484807，差约0.476ms，小于250ms边界。素材只读，不修改原资源；这不是微信GUI、手机、编码画质或网络性能测试。
发布：common/CookServer已同步新的测试程序和匹配符号。两个服务端EXE的SHA256与上轮完全相同，故不重复执行未变化程序的全量网关/功能/HTTP回归；历史88功能/160并发及HTTP证据见后文。本轮所有模块导入、产品PDB匹配、符号包解包回读、原厂MySQL DLL及服务端签名私钥边界均通过。INI、HiRedis.dll及libmysql.dll保持原哈希；未访问数据库、修改小程序/Account/网关，男声仍为原Windows SAPI逻辑。
CookServer1.0.exe 11463168字节 SHA256=290167F4B284761332CF734E6009BD0614A2159E1A25B73F17DCCCCDBDDDC17C
CookHttpServer1.0.exe 1126400字节 SHA256=7FB50F82DD323C06582E3DB7ED0DB1B419E7B38DE7EFFCAA9C3878CBE09F7319
CookServerTest1.0.exe 5612032字节 SHA256=11B7FB0784CB3E11FEAD5D35C84BC043466F8FE6704086299B40D9A38077D93E
HiRedis.dll 579584字节 SHA256=457A8DA690AE77DDDE950A5FC2FDAB67BBFFDBD490E1E43B992EDF570E290898
libmysql.dll 4720128字节 SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
符号包：common\CookServer\symbols-CookServer-20261019-inline-codec.7z SHA256=0F529BDF98C343A3C8C5D8CA7DE5BF2BFD49D7AE7657F3BB98DFEE932D881476
INI SHA256=37830284080251C94057711191BEC45FD4B715F7C2449FAEAAA3C0567D568CEE
原始构建、缺库、媒体探测及发布记录曾保存src/temp/CookCodecProps-20261019，永久摘要为本节；交付后只清理本批临时工作目录。旧符号归本轮备份后清理，common只留当前符号包。

以下为历史验证记录；原属性文件保留状态以文首为准。

CookServer与CookServerTest统一测试文档
版本：1.9（移除版本属性文件）
更新日期：2026-10-19
变更：删除CookServerVersion.props和两个工程中的Import。CookServer/CookHttpServer的Win32、x64 Release TargetName均直接配置为$(ProjectName)1.0；Debug仍为$(ProjectName)d。CMake/发布工具仍读取version.txt=1.0，改版本时须同步各入口。
边界：CookVideoCodec.props是视频压缩所需静态编码库路径、OpenH264链接及缺库检查，与Windows SAPI/Kangkang男声无关，本轮保留；无C++业务或小程序运行逻辑改动。
验证：两个工程的四组目标名及删除Import按XML检查；实际使用默认VS/MSBuild12工程配置生成统一sln，Release|x64和Debug|x64均通过，没有额外私有路径参数。Win32仅配置检查，CMake/Linux未实编。本轮仅构建配置调整，不重复计入上轮88功能/160并发全量结果。
运行验证：新Release产物在隔离MySQL/Redis中完成父进程及同版本HTTP子进程启动、注册及授权菜谱接口、视频播放地址和4096字节Range精确匹配、正常停止4项检查。媒体HTTP专项13/13通过，包含16客户端160次范围读取、取消/背压、中文/空格路径及失败回收。语音实现未修改，本轮不声称重新合成男声或执行微信GUI/手机测试。
发布：common/CookServer与经过验证的候选字节一致；导入、匹配PDB、符号包解压回读及私钥边界检查通过。INI、HiRedis.dll和原厂libmysql.dll保持既有哈希；不访问正式数据库，仅只读素材到隔离目录，不修改C:\CookServerRes。Account/网关源码和发布目录不改。旧符号移出common，只保留新符号包。
CookServer1.0.exe 11463168字节 SHA256=290167F4B284761332CF734E6009BD0614A2159E1A25B73F17DCCCCDBDDDC17C
CookHttpServer1.0.exe 1126400字节 SHA256=7FB50F82DD323C06582E3DB7ED0DB1B419E7B38DE7EFFCAA9C3878CBE09F7319
CookServerTest1.0.exe 5612544字节 SHA256=783E2BF656A23D728FFF79680E74E64127969006C8285C358C53C39DBDB86021
HiRedis.dll 579584字节 SHA256=457A8DA690AE77DDDE950A5FC2FDAB67BBFFDBD490E1E43B992EDF570E290898
libmysql.dll 4720128字节 SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
符号包：common\CookServer\symbols-CookServer-20261019-vs-fixed-version.7z SHA256=DF9F1D9ED40E44B3DE06A38D71A20593308C79310E1DD6E79CF1CCBF3FF69A7C
INI SHA256=37830284080251C94057711191BEC45FD4B715F7C2449FAEAAA3C0567D568CEE
原始构建、smoke、HTTP及release证据曾保存在src/temp/CookVersion-20261019；永久摘要见本节，结束后定向清理本批隔离资源和报告。

以下为历史验证记录，版本属性文件和配置以文首为准。

CookServer与CookServerTest统一测试文档
版本：1.8（媒体源码归并与标准VS构建）
更新日期：2026-10-19
交付：22个媒体/语音/共用.h和.cpp逐文件SHA256核对后全部迁入src/CookServer/CookServer，原src/CookHttpServer目录删除。两个vcxproj、filters及源文件同目录，仍生成两个进程；单一sln及单一CMakeLists.txt维护两个目标，业务源清单排除独立HTTP入口和三个媒体网络cpp。无运行协议和用户数据改动。
构建独立预期：删除旧目录后还能编译；执行对应version脚本后普通VS工程配置可分别生成两工程，不能靠测试命令额外指定私有SDK路径才能成功。两个工程的源/头/filters一致且引用存在，媒体目标没有引入数据库业务。只在x64验证，不把Win32、Linux、CMake或手机验收当作通过。
构建结果：实际Git sh执行version_release.sh（系统Python3.6.6），仅Configuration=Release和Platform=x64分别构建CookHttpServer.vcxproj、CookServer.vcxproj成功；最终再次执行version_release.sh后默认构建整个CookServer.sln成功。version_debug.sh后同样仅Configuration=Debug/Platform=x64分别生成两工程成功，无私有构建参数。旧目录不存在时统一sln Rebuild也通过，但私有参数那次不代替后续标准构建验收。
Debug修复与限制：第一次发现hiredis的MDd库与私有SDK的MTd冲突；统一全部私有C++依赖及应用为MDd并选择同一CRT后重新执行version和默认生成通过，未使用/FORCE或禁止不匹配检查。Debug媒体程序实际HTTP13/13通过。仍有第三方Libuv对象缺少vc120.pdb的LNK4099警告，不影响链接/运行；不称无警告或第三方符号完整。Release仍静态CRT，不把Debug运行时带入发布包。
最终Release验证：标准VS配置生成的两个程序与最终测试候选哈希一致。CookServerTest功能88/88、未执行0，8线程×20请求160/160；真实CookWx生产Wasm/TCP、已发布Account/网关及隔离MySQL/Redis组合14/14通过。覆盖真实Kangkang和女声中文合成/HTTP缓存、视频准备及并发Range、身份维持/替换/恢复、父进程正常与异常退出回收HTTP子进程。客户端JS本次未改，不把这些Node宿主测试说成微信GUI/手机测试。
HTTP专项：迁移后Release候选13/13，Debug实际13/13；发布后common程序另执行13/13。16客户端160随机范围精确、取消/背压、中文及空格路径、无数据库DLL启动、端口冲突失败回收、音频类型隔离和退出均通过。
源和构建配置检查：两份props仍为有效Import，分别统一版本及编码库；Windows version调用私有SDK准备，旧目录多余VSCode模板/用户数据库/单独构建入口已移除，Python字节码缓存清理。非Windows版本脚本保留CloudRebuild链，仅自查语法；未执行Linux/CMake构建。正常version生成的SDK留作后续IDE构建依赖，隔离数据库、报告及任务工作区清理。
复现：sh src/CookServer/version_release.sh，随后打开src/CookServer/CookServer.sln选择Release|x64；Debug换version_debug.sh及Debug|x64。自动验证等价入口MSBuild12 <对应vcxproj或sln> /t:Build /p:Configuration=Release /p:Platform=x64。功能入口node src/CookWxTest/scripts/gateway_v3_smoke.js --http-video --voice --bin=<候选目录> --output=<新报告目录>；HTTP入口node src/CookServerTest/CookServerTest/video_http_test.js <媒体EXE>（支持Release版本名和CookHttpServerd.exe）。
发布：仅CookServer产品及测试发布common/CookServer；INI、原HiRedis.dll、原厂libmysql.dll与原哈希相同。Account/网关程序只在隔离测试中使用已发布副本，源码及发布目录不改；不访问正式数据库，只读C:\CookServerRes中的既有素材复制到隔离目录，不修改原资源。三个EXE导入、匹配PDB、符号解包回读及签名私钥边界通过。新符号包保留4份匹配PDB，旧符号移出common并随本轮备份清理。
CookServer1.0.exe 11463168字节 SHA256=E9E1E713C6BC682F44D73387AF76CEB0D898150DF5DFBAA70BCF4E7D045B63B7
CookHttpServer1.0.exe 1126400字节 SHA256=E6AF6540498CADBB218432B84D1DCA33C46AC5BE33A7B2D8D48509FD921FAE27
CookServerTest1.0.exe 5612544字节 SHA256=783E2BF656A23D728FFF79680E74E64127969006C8285C358C53C39DBDB86021
HiRedis.dll 579584字节 SHA256=457A8DA690AE77DDDE950A5FC2FDAB67BBFFDBD490E1E43B992EDF570E290898
libmysql.dll 4720128字节 SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
符号包：common\CookServer\symbols-CookServer-20261019-source-merge-standard-build.7z SHA256=8CAAD74A735A8A47D3D22B9A6EA6C5222E8DB5F52A104D57F0180552DB33B352
INI SHA256=37830284080251C94057711191BEC45FD4B715F7C2449FAEAAA3C0567D568CEE
原始证据：src/temp/CookSourceMerge-20261019内的migration.json、version/standard构建日志、final-regression、HTTP和release；永久摘要为本节，结束时仅清理本批测试与工作目录。

以下为历史验证记录，旧源码目录和构建入口以文首为准。

CookServer与CookServerTest统一测试文档
版本：1.7（双工程统一VS入口与系统Kangkang）
更新日期：2026-10-19
交付：保留CookServer/CookHttpServer双进程、共用1.0版本；两个vcxproj及filters统一放src/CookServer/CookServer，外层CookServer.sln包含两个工程。CMake业务入口仍加入媒体目标，显式源清单保持分工。旧独立媒体sln、MSVC2022男声宿主及两份Python准备/构建脚本移除；发布包不再携带voice-runtime。
验证边界：实际构建Windows x64 Release/VS2013 v120，统一sln直接构建通过；两目标源码路径、各四种VS配置及不同GUID/中间目录自查。未实际执行CMake/Linux构建、Windows Server2012 R2、微信模拟器GUI、手机公网播放或CDN部署。
独立预期：男声必须为系统简体中文Kangkang，女声不得替代男声；无可用男声时能力查询与TTS/prepare错误明确。小程序未知能力/网络失败/隐藏重入不得覆盖新选择。媒体正文由HTTP进程从同一资源目录直接读取，不能跨IPC复制视频/音频字节。接口仍走原网关鉴权，Account和网关源码不修改。

最终结果：统一sln产物执行CookServerTest功能88/88、未执行0，并发8线程×20轮160/160。真实CookWx生产双Wasm/TCP宿主、已发布Account/网关及隔离MySQL/Redis组合14/14通过，包含视频Range与身份业务并行、会话替换/恢复、父进程正常和异常结束后HTTP子进程退出。测试宿主是Node，不冒称微信GUI。
系统语音：本开发机实际检测到可用Kangkang；男声真正合成中文完整操作，WAV282926字节、16kHz，经HTTP下载并复用缓存。系统女声WAV281966字节、16kHz同样通过。本次没有真实缺少Kangkang的系统镜像，因此服务端无Kangkang分支未实际执行，源码检查保留明确拒绝和不生成替代文件；客户端五项回归覆盖不可用、可用、网络失败、隐藏和旧回复竞态。
客户端：Node自检259/259（0失败、0跳过），官方编译器WXML27、插桩WXML27、WXSS33通过。不存在用Node语音接口测试替代手机听感或低端机验收的结论。
HTTP：最终候选13/13，实际发布common媒体EXE再次13/13；覆盖中文/空格路径、无数据库DLL独立运行、Range精确字节/边界、16客户端160随机范围、断开/慢消费者、分段请求头背压、音频类型隔离、端口冲突失败回收及退出。

单/双进程对照：media_process_performance_test.js创建两套隔离数据库/资源，关闭后台转码，使用相同原片，8并发读者×4轮×1MiB，每次逐字节核对。旧同进程诊断HTTP约535.78MiB/s，独立媒体HTTP约66.90MiB/s；首响应中位9.34/5.93ms，30次热缓存语音请求中位0.810/1.471ms。两种HTTP引擎不同，且文件缓存已热，不能把8倍吞吐差直接归因于进程拆分，也不能声称二者极限吞吐相同。当前4Mbps出口约0.5MB/s，远低于本地两种实现；控制通道额外约0.66ms，当前场景未见明显性能损失，因此按用户条件保留双进程。不同带宽、并发及资源配置需要重测。该对照在工程文件归并前执行，运行代码与最终交付相同，最终程序另做完整回归。

复现入口：
1. 在隔离工作区执行src/CookServer/version_release.sh准备匹配SDK，再由src/CookServer/CookServer.sln编译CookServer及测试目标；不覆盖正在使用的产品或SDK。
2. node src/CookWxTest/selfcheck/run.js；node src/CookWxTest/scripts/compile.js。
3. node src/CookWxTest/scripts/gateway_v3_smoke.js --http-video --voice --bin=<候选bin> --output=<新空报告路径>。
4. node src/CookServerTest/CookServerTest/video_http_test.js <CookHttpServer1.0.exe>。
5. node src/CookServerTest/CookServerTest/media_process_performance_test.js --bin=<候选bin> --output=<新空报告路径>。真实SAPI需要可读当前系统声音的正常运行账户，不修改声音注册表。

发布审计：三个EXE与最终联调候选SHA256一致；导入库、匹配PDB GUID/Age、7z解压回读、原厂MySQL DLL和服务端签名私钥边界全部通过。INI、HiRedis.dll及libmysql.dll哈希与此前相同，正式数据库及外部C:\CookServerRes没有改动。旧369文件/204204235字节voice-runtime先按完整manifest核对，再删除；仅当前四份匹配PDB归新符号包，不再保留CookOfflineVoice PDB。旧符号归本轮临时备份后清理。
CookServer1.0.exe 11463680字节 SHA256=00A03CA856A2DD904EC472F7DF9D94B653DE0C387AD47A98168AF016D99EB9F1
CookHttpServer1.0.exe 1126912字节 SHA256=C2C0BD42BE33DD6263F5C8B8C882D051615F3C2E58E59C648C65F9A622F7F3CA
CookServerTest1.0.exe 5612544字节 SHA256=CE12B13753B0503D3BF0FA65051EA0F9F3DA22B4E1593F94E1982CDC740E90EB
HiRedis.dll 579584字节 SHA256=457A8DA690AE77DDDE950A5FC2FDAB67BBFFDBD490E1E43B992EDF570E290898
libmysql.dll 4720128字节 SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
符号包：symbols-CookServer-20261019-kangkang-shared-solution.7z SHA256=719208D676CC10C4EF36AB55E73485D1BEC671BC8E0E726DBA281D66A61DDBFF
INI SHA256=37830284080251C94057711191BEC45FD4B715F7C2449FAEAAA3C0567D568CEE
证据归档：src/temp/CookKangkang-20261019中保留过构建、media-performance-final、consolidated-final、release及发布后HTTP报告；永久摘要为本节及哈希，原始报告和隔离数据在交付后定向清理。其他批次临时目录不删除。

以下为历史验证记录；其中旧神经男声、voice-runtime和早期分段传输的描述仅代表当时版本，不再作为当前部署说明。

CookServer与CookServerTest统一测试文档
版本：1.6（HTTP工程迁移）
更新日期：2026-10-18
交付：实际媒体服务及语音实现迁入新src/CookHttpServer工程，发布CookServer1.0.exe、CookHttpServer1.0.exe、CookServerTest1.0.exe到common/CookServer，版本仍为1.0。新媒体程序1125888字节，旧版8692224字节；无数据库及第三方DLL导入。两个进程继续共用只读启动配置及外部资源根，Account、网关、正式数据库和用户原片不修改。旧占位工程删除，不保留构建依赖。
范围与独立预期：GET/HEAD/Range/ETag字节语义保持；16客户端160次随机Range精确，取消/慢消费者不挡住健康读取；语音在媒体进程实际合成并经HTTP读取；父进程正常/异常退出回收媒体进程；拒绝无父通道启动和端口冲突，失败不影响正在运行的服务。只在隔离数据库/端口/资源执行，不把本机结果当作真机公网体验。
最终结果：Windows x64 Release/v120三个工程构建通过。CookServerTest功能88/88、未执行0，8线程各20次并发160/160；真实CookWx生产Wasm/TCP、已发布Account及网关、迁移后CookServer/HTTP组合14/14通过。覆盖视频处理后再签发、8并发读者32次视频Range与“我的”业务请求并行保留身份、真实中文男声/女声生成和客户端缓存、会话替换、重新核验及父进程正常/异常退出。HTTP独立专项13/13，候选及实际common程序各执行一次均通过：含新增端口占用失败回收，测试仅放HTTP EXE及INI、不带HiRedis/libmysql DLL，程序与资源路径含中文及空格。媒体字节从本地直接流式读取，未复制到IPC。
失败和复测：首次独立专项发现迁移时漏保留无参数启动的stderr诊断，恢复原有诊断后13项全部通过，未放宽断言。首次联调原生88项通过后，因私有测试目录未复制已发布网关依赖而终止；只读复制NetServerManager/Account测试程序后，重新跑完整批次通过。没有将中途成功冒充整体通过。
执行入口：node src/CookServerTest/CookServerTest/video_http_test.js <CookHttpServer1.0.exe路径>；node src/CookWxTest/scripts/gateway_v3_smoke.js --http-video --voice --bin=<隔离候选程序目录> --output=<全新报告目录>。真实Windows女声在可访问当前用户SAPI配置的环境运行，男声使用原随包voice-runtime；不修改注册表。测试程序及通用判定保留，原始报告/临时数据归测试工程，本轮结束后清理。
交付核验：common三个EXE与最终联调候选SHA256一致；EXE外部导入、PDB GUID+Age、符号包解压回读、原厂MySQL DLL和服务端签名私钥边界均通过。INI哈希与测试前相同，HiRedis.dll及libmysql.dll原文件保留。匹配符号包symbols-CookServer-20261018-http-project.7z包含服务端、媒体、测试、HiRedis及保留的CookOfflineVoice符号；替换旧符号包。发布后再次直接运行common媒体程序13/13通过。
边界：本轮迁移不改CookWx播放器及网络策略，不声明已改善4Mbps公网带宽或手机卡顿；未执行微信模拟器GUI、手机、Linux、32位及Debug验收。实际运行仍需同时部署配套的两个EXE，由CookServer自动启动媒体服务，不能单独双击媒体EXE冒充完整服务。
CookServer1.0.exe SHA256=FCCF91A06472637CC00E1736240C039CAF73B0E9466810D613D9B45D8FCEC018
CookHttpServer1.0.exe SHA256=436A58F1AF0CCE73CC82B6ADEB9DB6A1F1FBD48A87C8BB08779B6B037B56A723
CookServerTest1.0.exe SHA256=D9FC7D4503756294F8AA3420C6D05A2FE4CA084F1A79AA2925D84CB980659E09
HiRedis.dll SHA256=457A8DA690AE77DDDE950A5FC2FDAB67BBFFDBD490E1E43B992EDF570E290898
libmysql.dll SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
symbols-CookServer-20261018-http-project.7z SHA256=38E6CF2B8EAA6ADDBA78C00E384124A6AA1A8A7FCD61FD27BF228E241B288F0D

以下为历史验证记录，不表示本次重新执行。

CookServer与CookServerTest统一测试文档
版本：1.5
更新日期：2026-10-18

2026-10-18 当前发布回归：省流视频、两段步骤、灶台、创作草稿与心跳恢复
平台：Windows x64 Release / VS2013 v120。最终程序发布common/CookServer，CookServer/CookHttpServer共用1.0版本号。Account/AccountServer及网关产品未修改或发布；运行时保留原HiRedis、原厂MySQL DLL及现有语音资源，INI仅作配置，资源仍在外部CookServerRes。
结果：CookServerTest原生88/88通过，包含真实中文男女声；8线程×20轮并发160/160，失败0。实际生产双Wasm/TCP/网关/独立Account/Cook及隔离MySQL/Redis组合共15项通过，包含HTTP视频32次并发Range与我的页身份并发、正常/异常关闭媒体子进程。新专项cooking_drafts_test.js共15/15通过，另有48个并发排程预览；CookWx自检254/254通过。官方编译27个正式WXML、27个插桩WXML及33个WXSS通过。Node宿主不是微信GUI或真机运行。
创作专项：新付费草稿不送审且仅本人可见；Save改变内容才改草稿版本；重复保存与重复提交不扣额度；显式提交才审核中并关闭按钮；审核中修改不改变旧提交，旧结果不覆盖新草稿；作者与版本越权拒绝；免费草稿显式提交后直接发布；恢复已提交内容不能再次送审。历史切换前台/后台双向回放、中文和emoji说明、MySQL重启恢复及INI字节不变通过。
排程专项：每菜数组顺序严格串行，后台拆至少5秒前台准备与等待，所有前台互斥，后台等待期间其他菜可穿插；同菜多灶、跨步骤保持与结束释放、交叉持有防死锁通过。灶台数0/9/负数/小数/字符串/null、重复和越界灶号、结束未占灶、准备少于5秒等边界拒绝；1台不足拒绝、8台上限及独立单菜估时正确。原步骤和准备阶段的个性化及实际用时分别持久化，运行中加时、完成、跳过保留跨菜释放依赖。
断线专项：保留生产PING/PONG；故障夹具丢弃TCP入站字节且不发送关闭通知，用注入的单调时钟触发真实心跳超时，再等待实际30秒底层重连窗口耗尽；空闲页面仍自动建立新TLS并在线刷新同UID、普通VIP0，全程不重新登录、不重放业务写操作。网络不可用/隐藏/退出/权威会话替换时的恢复抑制通过。公开服务器另做100秒匿名只读观测，心跳持续正常；这不代表已复现用户手机断线原因。
视频专项：实际旧片46389264字节（44.24MiB，132.749秒，约59.34fps）生成20077553字节（19.15MiB，约30fps）的H.264/AAC faststart版本，减小约57%；视频约1106Kbps、音频约96.86Kbps，2秒关键帧。原片SHA256未变，原路径保留。optimizer专项11/11通过，覆盖并发排队、相同内容复用、重启、失败文件、取消和高效无音轨重封装；真实解码12次前后跳转及AAC至EOF通过。缩略图71893降至13586字节。独立HTTP专项12/12、16客户端160次随机Range为此前本轮同媒体实现的已通过测试；当前最终组合另实测HTTP视频32次Range与业务并发。
语音专项：正常本机用户环境真实男声和女声合成完整“步骤名+操作说明”，由独立HTTP进程提供真实WAV，客户端HTTP接收并复用缓存；男声验证随包神经语音24kHz，未用女声冒充。长说明分段完整保留，覆盖连续emoji的UTF-16/UTF-8边界。受限测试账户曾因SAPI注册表0x80045040失败；枚举正常本机用户中文慧慧后，在正常用户环境重跑通过，没有修改系统注册表或放宽判定。
修复与复测：首轮新增步骤使旧测试的固定timeline数量不再成立，已按准备阶段契约修订；旧发布回归明确执行Save与Submit两步。完整重启暴露历史差量只更新active、未更新冗余taskMode的问题；回放现从active重建taskMode，增加双向切换和重启用例，最终同一完整数据集重启通过。没有把首次失败算作通过。
执行入口：node src/CookWxTest/selfcheck/run.js；node src/CookWxTest/scripts/compile.js；node src/CookServerTest/CookServerTest/cooking_drafts_test.js --bin=<候选程序目录> --output=<全新报告目录>；node src/CookWxTest/scripts/gateway_v3_smoke.js --http-video --voice --recovery --bin=<候选及Account测试程序目录> --output=<全新报告目录>。真实SAPI需可访问正常Windows语音配置；全部数据库、账号、端口与资源隔离，不对正式数据执行故障和并发测试。
交付检查：最终EXE/依赖哈希、PE外部导入、PDB GUID+Age、7z解压回读及客户端无服务端签名私钥校验通过；当前3个EXE与本次最终集成测试一致。无需在服务器另装FFmpeg/OpenH264；软件编码器静态随程序发布。首次启动旧视频在后台处理，处理完成前显示进度，不提供半成品URL。4Mbps共享公网、真机拖拽体验、微信后台限制与真实外部登录/支付仍待对应环境验收，不声称已全部验证。
报告归属：本轮原始证据曾位于src/temp/CookPlayback-20261018及CookWxTest自己reports/temp。完成交付后仅清理本轮有归属的构建、报告及隔离数据；正式可复用测试保留，本文保留结果和精确发布身份。
CookServer1.0.exe SHA256=F4DC2D4E18B1F1A6657C459003585340CCF2184DB1FE15F24F45C8987A7C3C9E
CookHttpServer1.0.exe SHA256=E10584835006C8764EEC22C94EE7CC1BD23B4ED390F4AB48DBF92E872298F4E7
CookServerTest1.0.exe SHA256=6980E51FDA8AA9DA1CE37E54EB5D933026D78BEBB3767D02129AE49B896260D5
HiRedis.dll SHA256=457A8DA690AE77DDDE950A5FC2FDAB67BBFFDBD490E1E43B992EDF570E290898
libmysql.dll SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
symbols-CookServer-20261018-playback-cooking-drafts.7z SHA256=AAF671D93D16C4664BC33570DBDDEBEAA3B21C2B3EA832131D41E158D589C299

以下为历史记录，不表示本轮再次重跑。

CookServer与CookServerTest统一测试文档
版本：1.4（登录与VIP操作入口）
更新日期：2026-10-18
本轮交付：2026-10-17完成会员入口及Cook身份到期显示修正，2026-10-18完成最终复核。使用gateway-rebuild-20261017私有静态依赖重编CookServer1.0.exe、CookHttpServer1.0.exe、CookServerTest1.0.exe及HiRedis.dll，已发布common/CookServer。原厂libmysql.dll、INI、资源、正式数据库及语音运行时保持；不修改或发布Account模块和网关。
本轮最终：CookWx自检232/232；官方WXML编译26/26、插桩模板26/26、WXSS32/32。真实双Wasm/网关/新版AccountServer/独占MySQL及Redis组合18项PASS，其中CookServerTest功能87通过、1语音关闭未执行，8线程各20轮并发160/160。独立发布版CookHttpServer真实HTTP12/12，含16客户端各10次随机Range、取消/背压及退出。最终报告src/temp/CookAccountVip-20261017/published-regression/result.json及http-published.log；自检入口src/CookWxTest/selfcheck/run.js，不把Node宿主写成微信GUI。
新增服务相关94至100见src/CookServerTest/CookServerTest/gateway_account_test.js，由gateway_v3_smoke.js --vip执行：VIP0建单复用、答错次数和换题、确认履约后再查身份、同单不重复加时/产品与管理员角色隔离、断线和重新密码登录保留权益、取消不影响已履约权益、受控到期后原始Cook响应也为普通VIP0、退出清除内存订单。受控到期只调整本批随机测试用户产品100到期值，不改变系统时间，不访问正式账号库；不是实际等待180秒完整周期的验收。
GUI边界：早期批次实际微信密码登录/VIP0布局和账号安全页检查通过；完整会员GUI尚未通过。先后遇到App.enableLog超时、自动化返回导航不执行、App.callWxMethod错误，以及最终新批次在项目归属检查的App.callFunction超时，最终未进入会员页面操作。错误及失败报告保留，没有降低断言或用Node成功替代GUI。测试设施新增可关闭日志采集并通过小程序onError/onUnhandledRejection观察异常；禁用console采集的批次不声称控制台无错误。真机、公网、真实短信/微信/QQ渠道及真实支付均未验证。
发布核对：EXE/DLL导入、匹配PDB GUID/Age、7z解包回读及全部哈希通过；common当前文件与本轮最终测试二进制一致。符号包symbols-CookServer-20261017-account-vip.7z包含CookServer/CookHttpServer/CookServerTest/HiRedis及保留的CookOfflineVoice匹配符号；两个旧符号包已备份到本轮release/previous并移出common。只发布Cook产品，未部署远端，AccountServer需使用维护方已发布的新版本。
CookServer1.0.exe SHA256=10AE9B848E206561DF1F936089C3DA5166C117F366FC343EDA48B51D9761DB96
CookHttpServer1.0.exe SHA256=86BD0278E576D708997D7888AEAF0FC2187E3E141F2218F9C623750A577AF4D4
CookServerTest1.0.exe SHA256=94C6A2BA036DF64924E15744E26DB48CF6B796EABBF5859AE4A6FE63D92C0978
HiRedis.dll SHA256=457A8DA690AE77DDDE950A5FC2FDAB67BBFFDBD490E1E43B992EDF570E290898
libmysql.dll SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
symbols-CookServer-20261017-account-vip.7z SHA256=A023FF1C9B5FE628BA8AEFF1647971F9DD3FCD434286F6C5F9498725EB6AD2F8
完整清单src/temp/CookAccountVip-20261017/release/release.json；本轮构建入口build_standalone_gateway.py --scope cook --applications-only，复用依赖时使用本轮私有拷贝，不覆盖共享SDK。首次新增单元执行因测试误用默认导出的loadAccountForTest失败2项，修正测试加载后通过；首次集成在vipUntil数字/字符串测试预期处失败，修正为真实类型并增加原始响应检查后通过，产品接口未改为迎合测试。开发期发现微信随机源返回ArrayBuffer与Node Uint8Array不同，生产适配已兼容两者，新增239覆盖非零及无效随机源。

以下为2026-10-17网关调用方同步的上一批记录：
当前交付：gateway-rebuild-20261017用全新私有静态SDK重编并发布CookServer1.0.exe、CookHttpServer1.0.exe、CookServerTest1.0.exe及HiRedis.dll；原厂libmysql.dll、INI/资源/正式数据库/语音运行时保持。新LibuvTcp对象布局随NetWork/NetSender一起同步编译。
本批真实Cook双Wasm/TCP/网关/Account/隔离MySQL及Redis7项PASS；独立CookHttpServer真实HTTP12项PASS。全网关32组和Account23项另见common/NetWorkTest/测试文档.txt，不作为Cook全量业务/语音或官方GUI重跑。完整身份及7z配对校验见该文第八节，原始报告src/temp/gateway-rebuild-20261017/cook-gateway-final及cook-http.log。

以下为此前2026-10-16批次的历史记录：
2026-10-16当前测试与发布目录说明
发布目录统一为common/CookServer，两个EXE和匹配符号在一起。以下历史common/CookServerTest路径只标识旧记录，今后统一使用common/CookServer；旧86项为历史，本轮登记88项，87通过、1语音未执行，短压力160/160。
当前原生HTTP专项结果与最终产物身份见文末本轮发布记录。下面保留网关与原HTTP测试的历史事实，不把历史通过算作本轮重跑。

CookServer测试文档
2026-10-16当前交付：网络完整33组、原生75项、诊断Wasm47项、账户服务15项通过；Cook共9项含2项官方GUI，Luma实际Qt账户链路通过。用例、环境、历史阻塞及当前发布身份见common/NetWorkTest/测试文档.txt第一、六、七节。common中的reports已清理，以下历史批次不覆盖当前摘要。
2026-10-16工作流结束说明：用户要求结束全部工作流。网络初版与网关集群两条流程的成果已归位到正式源码、发布程序和需求/开发/测试文档；原始报告、日志、截图、临时工具链、隔离测试数据、构建中间文件及旧版本过程备份按规则清理。下文历史批次名和报告文件名仅标识当时验证范围，不再作为可访问文件；最后发布身份及验证摘要以common/NetWorkTest/测试文档.txt第一、六、七节为准。正式源码、可复用测试、当前程序及匹配符号、配置和语音资源保留。迁移备份曾在结束时保留；CookServer中的旧迁移源、备份及工具已按用户后续指令移除，真实数据库未删除。本次结束不新增功能或目标系统验收。
版本：1.2
更新日期：2026-10-16
本次报告归档：本进程最新账号批次：7项Node真实TCP业务加2项官方微信GUI全部通过，覆盖注册/登录/VIP0、菜谱、改密伪造拒绝、取消预检、重新鉴权及手机会话替换、未绑定提示和独立验证入口。官方基础库3.17.4，errors为空。本批关闭语音、没有跨节点Account；男女声/媒体与跨节点的已通过事实属于下文各自历史专项，不能冒充此次重跑。
本次整理只复核原报告和实际文件哈希，未重新编译或执行功能测试。发布程序、配置、资源和匹配符号保持原字节；后续测试把输出放独占临时目录，结束后归入本文再删除reports。
范围：本次v3基本版及精确发布文件回归。既有HTTP/菜谱/排程/审核历史测试记录保留在开发文档和src/CookWxTest/测试文档，不能作为本次全部功能重测的证据。

一、实际通过
Windows x64 Release静态构建，Cook只动态依赖HiRedis.dll及原libmysql.dll。T9-final-cook-2及T11-common-cook均使用真实隔离MySQL/Redis、独立AccountServer、两个认证网关、生产CookWx客户端和Wasm；注册/登录、初始非法→普通VIP0、菜谱、MP4/JPEG、跨节点账户查询、入口A故障→新Cook→同UID REFRESH/VIP0→新媒体、手机替换旧会话通过。
T9-wechat-v3-4官方微信开发者工具真实WXWebAssembly＋wx.TCPSocket登录，普通VIP0实际布局与截图通过；最终common组合官方GUI复核报告T11-common-wechat，状态以报告和下文发布记录为准。Qt Luma也通过同一内部Account服务闭环。
14项网络基础、AccountServerTest 7项基础通过，具体ID及报告索引见common/NetWorkTest/测试文档.txt；没有在此重复运行全量HTTP或压力。

二、部署与保护
精确common文件来自历史发布清单（原始文件已清理；最新身份见NetWorkTest测试文档第七节）；发布脚本核验所有变化模块PDB身份和7z解压字节，原libmysql SHA256固定为EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD。
common/CookServer不含AccountServer、便携Python、隔离数据库/资源、旧zip、gateway-tools或local-gateway。旧AI产生的材料移至工作流baseline/common-release-cleanup，真实CookServer.ini、C:\CookServerRes、外部MySQL/Redis数据未动。两个服务分别在各自目录启动，操作见开发文档第七节。

三、未测
没有线上部署、完整压力/所有边界、不同物理主机、公网吞吐、Mac/Linux/手机实机或全量播放性能验收。Windows开发工具结果不替代手机帧率；改TCP不是卡顿已优化的证据。MySQL/Redis收尾只终止本批自有进程，不冒充其优雅退出。当前多实例网关能力不等于Cook快照数据库具备多机数据一致性。

发布记录（2026-10-15 Windows x64 Release）
CookServer1.0.exe SHA256 23B7032DC588DEE819ED175B843F8DD50C904DB00979E2810644CA5CBBCAF3E2
HiRedis.dll SHA256 098F8EF98C8318C28B8A4474546C4007D102E2F3EFCC610CE6BDB7B0F9338EE4
libmysql.dll SHA256 EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
匹配符号：common\CookServer\symbols-CookServer-20261015-gateway-v3.7z
发布核验：PE导入、RSDS/PDB GUID/Age、7z完整性/解压字节与客户端无网关签名私钥均通过；原厂libmysql缺PDB不冒充符号完整。
发布文件最终复核（2026-10-15）
T11-common-cook实际PASS：精确common文件的真实多节点Cook/Account、媒体、入口故障新TLS/REFRESH及会话替换；T11-common-luma实际PASS：精确common的Qt标题/DialogManager注册VIP0/退出/登录；T11-common-wechat实际PASS：最终生产Wasm和桥接JS、精确common服务、官方微信真实TCP登录与可见普通VIP0。
NET_SENDER_IN_PROCESS分支在Windows宿主实际编译、链接并运行C API创建/状态/压缩配置/销毁通过，未链接ProcessWork；报告build/embedded-sender-check/result.json。它不能证明Android/iOS目标编译。
正式Luma安装包构建成功，未执行系统安装；可选服务器zip只输出src/temp/NetworkV3Release/servers.zip，15个白名单运行文件、分目录及解压逐文件SHA验证通过，没有把zip或测试数据放回Cook运行目录。
完整压力、全量历史边界、跨物理主机/公网与其他目标实编译仍未执行，结论不扩大。

2026-10-16 媒体专项实测与发布（本节优先于此前未测范围）
结论：历史批次T33-urgent-next（原始报告已清理），真实生产Wasm、wx.TCPSocket、NetServerManager、CookServer、AccountServer与隔离MySQL/Redis，12项全部PASS；未使用HTTP媒体旁路。首次非法→密码登录→普通VIP0实际可见布局通过；男女声分别真实生成119406/120366字节WAVE并经TCP下载，真实排程3376ms进入pages/cook/cook，8任务。
真实132.748秒/46389264字节视频：三个冷缓存目标33.187/79.6488/6.6374秒，定位耗时2952/4094/5583ms；原T15-video-before-2相同三目标为14001/18109/18978ms，缩短约70%至79%。先等真实原生时间事件确认，再检查继续前进，不以用户请求位置冒充播放位置。已缓存定位1064ms。
连续检查跨过至少两个后续分片，三代播放状态、原生节点始终不超过2、逻辑进度不倒退；这一段最长观测无进度间隔1325ms，不代表无缝播放或所有视频都已优化。冷缓存仍需完整下载并提交当前MP4，关键帧前滚、网络速度和模拟器桥接仍影响速度。没有真机帧率/公网/全量压力结论。
Node真实TCP组1290924字节MP4及71893字节JPEG合计969ms（前T20约4.1秒）。这不是微信GUI耗时；原生普通Sleep(2)在真实服务约15.5ms，sleepPrecise后约2.8ms为本机观察，不保证各系统实时调度。
文件宿主最终使用异步fd按偏移write与字节数检查，独立路径读回当前块后ACK，最终关闭/全长/整文件摘要和rename后成功；不使用同步文件API或每块appendFile。视频默认预算32MiB，配额失败保留原始原因、清理非固定LRU并只重试一次。T25至29曾实际失败，原报告现已清理，失败事实保留在本文，不能拿它们称连续播放通过。
补充回归：T24-unit/player-final.tap 106/106，含24项缓存存储检查及200轮纯缓存状态切换；这不算网络压力测试。native.csv九项PASS，Wasm文件宿主6/6，微任务唤醒2/2。T32-common-desktop使用精确发布程序完成生产Wasm双服务/同号隔离、大包、真实NetSender→NetClientManager跨进程65537字节、伪造额度拒绝且正常客户端继续PASS；T32-common-mesh使用精确发布程序跨节点Cook/Account、媒体和入口故障恢复6项PASS。
发布：历史批次T32-media-publish（原始报告已清理），9模块哈希校验及PDB匹配通过，6个产品各保留一个symbols-*-20261016-media-fix-v1.7z；旧符号包过程副本已随工作流结束删除，正式目录保留当前所需符号。Cook仍只两约定DLL，libmysql原件哈希保持；未发布数据库、配置、私钥身份或媒体数据。
更新方法：服务器替换common/NetServerManager/NetServerManager1.2.exe及common/CookServer的CookServer1.0.exe/HiRedis.dll，保留原libmysql.dll、INI、数据库、gateway身份和CookServerRes。AccountServer本轮仅重链静态依赖，没有迁移真实账户；不要以此当作MySQL纠偏完成。小程序用src/CookWx重编，正式175.24.198.162:5203与生产Wasm哈希保持，微信不需要NetClientManager。用户部署尚未代执行。
MySQL迁移工具另见src/AccountServerTest/AccountServerTest/AccountServerTest.h中的迁移摘要，T13/run-7实测13/13；真实mysql.data尚未收到，AccountServer MySQL持久化改造和旧账号迁移仍未完成。本轮未修改用户真实MySQL/Redis/CookServerRes。

本批文件身份：
CookServer1.0.exe SHA256=DE49E5E5DFD1E8E552F1F27F0C3809D5D4FF4DE6CB983C04FC0A894969933878
HiRedis.dll SHA256=098F8EF98C8318C28B8A4474546C4007D102E2F3EFCC610CE6BDB7B0F9338EE4
libmysql.dll SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD

2026-10-16 最终发布验收（本节优先于此前历史未测状态）
T36精确发布回归：21套全部通过，含74项原生、3节点8客户端100轮压力、慢通道隔离、断线重连、30秒总恢复预算、真实IPC及上传下载；未测试跨物理服务器和长期耐久。
common-r2-gui：官方微信真实Wasm/TCPSocket/原生视频，共12项通过，错误数组为空；非法→真实登录→普通VIP0可见，男女声真实生成并进入8任务排程。冷定位2637/3981/4416ms，缓存定位1025ms，跨分片最长观测无进度1186ms；未承诺无缝或手机真机性能。
common-r2-cook-mesh：跨认证节点Cook/Account、媒体、入口故障恢复及手机会话替换通过。common-r2-luma：精确common的Qt标题/DialogManager注册VIP0、退出及登录通过。
另有Wasm ASAN/UBSAN46/46、CookWx自检210/210、AccountServerTest真实MySQL11/11通过，证据见NetWorkTest测试文档。
本次目标Windows Server2012 R2 x64：静态Unicode男声宿主和旧计时退路已验证；没有目标系统实机，实际运行证据来自开发机及强制旧分支。Ubuntu未交付完整构建/语音适配，Windows包不能直接搬过去。
该历史发布曾逐项核对程序/PDB及语音哈希；当前身份见common/NetWorkTest/测试文档.txt第七节及voice-runtime内正式manifest。仅保留当前产品符号包，14个旧包已随流程结束删除。未改用户INI/身份/媒体/正式数据库；13个本轮独占测试库已按INI精确名单清理，6个正式账号/VIP及Cook快照前后校验相同。
本工程发布字节：
CookServer1.0.exe SHA256 5DD2795CB220DFDEB8A69DA03EA25117519D394A10EEAF1A4245470FD24A66D1
HiRedis.dll SHA256 098F8EF98C8318C28B8A4474546C4007D102E2F3EFCC610CE6BDB7B0F9338EE4
libmysql.dll SHA256 EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD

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
CookServer1.0.exe SHA256=03D6233D2B131539C95B2B70F0CED211477E9099A9A3CDD388619ABC773ECAFA
HiRedis.dll SHA256=098F8EF98C8318C28B8A4474546C4007D102E2F3EFCC610CE6BDB7B0F9338EE4
libmysql.dll SHA256=EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD

2026-10-16结束清理实核：两条网络工作流均已结束；11个工作流/测试/缓存/日志目录已整目录删除，清理文件逻辑大小约38.30GiB。正式程序、依赖、符号、配置及用户备份等493个固定文件SHA256与清理前一致；另一个nodes.cache由正在运行的Luma目录NetClientManager更新，原地保留，不回滚运行状态。用户随后明确授权停掉本机MySQL，已使用mysqladmin正常关闭3306实例（原PID6524），确认退出后删除最后两份启动日志及mysql-transfer-20261016-010225-320deb54目录；数据库data目录保留，mysql.data、导入前备份及SQLite/WAL/SHM五份备份SHA256均未改变，不再有这项待清理内容。当前SplitViewer、正式CookWx开发工具项目及NetClientManager保持运行。

2026-10-16发布目录精简：用户确认迁移已完成，明确不再保留CookServer中的旧account.sqlite及WAL/SHM、mysql.data及导入前备份、迁移锁、导入导出CMD和独立迁移说明；这些均从本发布目录删除，真实MySQL/Redis及CookServerRes没有删除。CookServer默认v3网关模式，直接启动EXE，移除可选start_gateway.ps1并同步打包清单；可复用维护源码仍在src下。离线语音说明合并到开发文档；network-third-party.txt是静态依赖版权/许可文本，随程序保留；voice-runtime保留完整模型、程序及许可。正式发布目录只保留EXE、HiRedis.dll、libmysql.dll、INI、voice-runtime、当前符号、三份正式工程文档及第三方许可声明。此前保留源库/备份及路径的叙述仅是迁移历史，不能据此要求当前发布目录恢复旧文件。

历史CookServerTest用例、边界与迁移记录（合并保留）
CookServerTest 测试文档
2026-10-16发布目录复核与协议范围
此目录保留原HTTP兼容测试进程，其最新既有批次为2026-10-12的86项功能与160请求短压力；当时被测服务版本见文末身份。本次没有重跑，不把旧HTTP结果当作当前v3网关部署的完整复测。
当前TCP网关、Account转发、官方微信账号及媒体专项分别见common/CookServer/测试文档.txt、common/NetWorkTest/测试文档.txt。正式v3服务不能直接作为旧HTTP入口运行全部86项；兼容测试需按既有隔离HTTP宿主启动。两类用例保留且不能互相替代。此目录无reports，后续报告在测试运行期生成，结果归档本文后清理；不迁移或删除此既有Test进程。

版本：1.15（扁平资源根回归）
更新日期：2026-10-12
测试对象：src/CookServer/CookServer 与 src/CookWx 对应服务端契约。

历史实际验证与发布（2026-10-10，头像与身份升级）
VS2013/MSBuild 12 的 Release|x64 构建成功，最终两工程均0错误/0警告。测试使用最终候选EXE配合common原有依赖，只在127.0.0.1:15207、MySQL13316、Redis16389的新建隔离库运行，未修改远端生产数据库。
最终批次2026-10-10T09-52-24-676Z-27784：功能69/69通过、0失败、0未执行，语音provider=windows_sapi并实际合成；8线程×20次短压力160/160请求成功，失败0，平均12ms、最大29ms、最小0ms、总计286ms。短HTTP压力不证明长时间稳定性、头像并发上传容量或生产数据库容量。
新增67覆盖真实PNG及JPEG、旧版本不可读、公开资料和跨账号隔离；68覆盖损坏、截断、矩形、伪造身份、路径穿越、真实1025×1025图片拒绝、512KiB字节上限接受及超一字节拒绝，失败后旧头像仍可读取；69覆盖系统账号密码登录、角色、7道菜实际归属/制作权限、免费新菜默认加入与付费新菜不自动加入、普通注册不能自授管理员角色。
CookWxTest 51号最终批次2026-10-10T09-56-09-760Z-21648真实通过：构造旧system快照并清空本批Redis，重启新服务器后检查qmzdc内部ID、昵称/角色、旧token、头像文件69字节、作品、关注、私信、个性化和幂等键；管理员xylsxyls的原内部ID保留，其他账号普通角色。再次清空Redis冷启动仍一致。qmzdc账号名被其他ID占用时启动非零退出且不开放HTTP，MySQL旧快照不被覆盖。该测试创建的是隔离账号，不能据此断言生产xylsxyls的具体ID字符串。
发布仅替换common/CookServer/CookServer1.0.exe、common/CookServerTest/CookServerTest1.0.exe和7个内置菜谱资源的作者身份字段，未改本轮INI、数据库、上传文件及既有DLL。发布后批次2026-10-10T10-00-21-825Z-29176从common复制实际部署组合，在新隔离库启动并通过/api/health；哈希与被测候选一致，所有本批进程随后停止。Windows子进程终止不作为优雅退出验证。
CookServer1.0.exe SHA-256：43226EDBCAD95C52DB795E32045596F0FDA487D5250F1FCB7116C0C0B13AF97F
CookServerTest1.0.exe SHA-256：7E00C85276269774137F2560EBCD0BA4C83B15AD1263F2C901A78F60F90DD736
未变HiRedis.dll SHA-256：20152FE245C4357A17093005FA1FF649F70C64C0EAF3B169D261805FF6C9C06D
已核对EXE RSDS与PDB GUID/Age：服务端d7647ef6aa60cb47874a3f51294d216d/age8，测试9019afc631f74c489efd9e03219da9d8/age8。PDB SHA-256分别为F283F3236C36A349C86EAC6CD67CFC31798AFE53360B76FD0F3610D36598F6F6、B39C43371A401B6FBC1C042C895E1467FA4D6015A72FB2BF6085B87203042219。
新符号包symbols-CookServer1.0-20261010-avatar-identity.7z与symbols-CookServerTest1.0-20261010-avatar-identity.7z仅保存各自变化模块的匹配PDB，均已完整性检查并解压逐字节哈希核验；未变依赖关联上一版ui-refine符号包，旧包保留。供应商libmysql等既有缺失符号不宣称完整。两个新7z的SHA-256分别为CC531538A0E0846316FA7FDDB8BE7F67D3C23147BB3B5EFBB98EB6ECF1AA2FD1、61A22830DA8E77F14C54F8248DDA6C7C66306F3F607C50351ABF4782AE3C7164。
历史失败如实区分：本轮受限进程首次启用SAPI报0x80045040（无法读取语音注册表），为68通过/1失败；正常Windows权限下以同隔离配置重跑最终69全部通过，未将该失败算通过，也没有关闭语音降低预期。早期51号测试上下文与响应字段读取错误修正后重跑，不作为成功结果。
客户端最终159项辅助及官方编译通过，50号GUI在进入裁剪前的.ghost-btn元素查询超时，未通过；照片EXIF方向、真实相册/拍照权限、移动/双指/角点缩放、保存后的各页头像一致及低端手机性能需要人工验收，详见src/CookWxTest/测试文档.txt。服务器升级前备份数据库与data；首次启动自动迁移，回退旧EXE不能撤回ID迁移，必须配套恢复升级前数据备份。

一、测试原则

CookServerTest 通过真实 HTTP 请求检查 CookServer，不以函数调用、旧 EXE 或日志输出代替结果。每条用例检查网络解析、状态码、JSON ok 值、关键字段和实际业务结果。测试期间禁止把目标指向生产服务器：用例会创建账号和 token、执行钱包与菜谱变更、发布视频、写评论/互动，并可能写入 Redis/MySQL。

CookWx源代码检查和Node平台契约回归由CookWxTest执行，不能代替实际小程序运行。触摸、原生遮罩、逐帧解码、WebGL、音频、拖动缓存命中、网络权限和手机性能须在微信开发者工具与目标真机验证；官方工具已编译并显示登录页，但Page.getElement元素查询仍超时，完整界面用例没有通过结论，详见CookWxTest测试文档。

二、服务端自动用例范围

新增CookServerTestMenuSocialCases的54至61及CookServerTestCoverCases的62，保留1至53编号。54加入与购买分离、未加入付费菜不出现、重复购买不重复扣费；55免费移除/重复移除、已购禁止移出、加入/查看置顶；56公开字段白名单、非法媒体模式、未知用户与伪造身份拒绝；57粉丝计数、列表、互关好友与取消；58关注发送边界、单向免打扰/互关关系、双向会话、已读与越权隔离；59真实原视频详情和菜谱poster引用，无纯色字段；60全部7道内置菜食材正克数、步骤不超过八字、voiceText只用标题；61八字接受/九字拒绝、非法单位/零克、图片大小格式和上传归属；62真实1×1PNG上传并绑定本人菜谱、文件字节一致，2×1/假JPEG/未发布访问/他人引用拒绝，图片不充当视频。所有断言走真实HTTP和新建本地数据库。重启恢复另由CookWxTest 44号实际重启两个本批进程验证。

新增CookServerTestUiRefineCases的63至66，保留1至62编号：63本人简介20/21字、中英文、空串、错类型、控制字符、无效UTF-8、伪造他人身份、跨账号/钱包隔离；64头中尾真实插入、先后排程时刻、禁用穿透、删除/重置；65完整顺序重复/未知/缺失/原步骤乱序、错类型、0时长、冲突ID、循环/未知依赖、256接受/257拒绝、拒绝后旧配置不变及旧客户端兼容；66首次首页/原视频作者一致、三用户真实点赞总数及个体点赞/关注/收藏隔离。

新增CookServerTestIdentityCases的67至69，保留1至66编号：67真实PNG/JPEG头像上传、公开下载逐字节核对、本人/他人头像隔离、更新版本地址及首页/资料统一；68空/假图/矩形/超字节/超像素、无效token、伪造目标用户和错误下载键拒绝，失败不改旧头像；69指定系统账号实际登录、错误密码及重复注册拒绝、7道内置菜归属及制作权限、系统新菜发布身份/免费默认菜单/付费非自动加入。隔离冷重启补验旧system迁移为qmzdc、三类角色及头像引用与文件恢复，重复启动不重置数据；真机裁剪方向、拍照权限及手势需CookWx人工验收。

当前 Runner 覆盖注册/登录态、语音生成与预取、伪造 userId/无效 token、签到和服务端广告等待、购买幂等、金币/元宝、个性化读取/保存/排程、评论、关注、点赞、自定义菜谱草稿与发布、草稿权限和循环依赖拒绝、视频分块上传及无菜谱发布、feed、Range、看过上报、时间片生成及服务端缓存、健康检查、菜单分类、轻量/完整排程、未拥有菜谱排程失败、OPTIONS、404、超大请求体和接口错误。

视频上传用例使用 --resourceRoot 指定根下的 video/cook_000001.mp4（兼容旧res/video）作为二进制素材，检查旧路径注册接口失败、分块空隙被拒绝、完全相同的重复分块幂等、完整上传、发布和时间片 MP4 响应。时间片用例检查文件签名、时间头、重复请求复用缓存、最大时长和越界区间。

媒体分区补充51至53：创作列表仅本人已发布视频，空账号/无效token/伪造userId不得读取他人创作；collection同时接受视频收藏与菜谱关联收藏，双重收藏同一videoId只返回一次，取消一侧仍保留另一侧；created/collection分页排除已加载ID，重复/归一ID不重返，不影响推荐/liked/favorite原有语义，收藏查询不重置已看状态。使用真实已上传发布素材与两个隔离账号，经HTTP断言归属、唯一ID和封面URL，不能以标题去重或凭客户端过滤冒充服务端正确。

压力测试目前由固定数量线程并发发出 HTTP 请求并统计成功率和耗时；默认 16 线程、每线程 50 次。它不是长时间 soak test、上传压力测试或数据库恢复测试；这些范围没有证据时不能写成已通过。

三、构建和运行

1. 使用目标 Windows 工具链构建 src/CookServer/CookServer.sln 的 Release|x64，再构建 src/CookServerTest/CookServerTest.sln 的 Release|x64。VS2013/MSBuild 12 工程依赖与 FFmpeg x64 链接库必须正确。构建记录保存命令、配置、退出码、内部日志、目标 EXE 时间戳和哈希。
2. 将本轮 CookServer 构建结果及其需要的 DLL、CookServer.ini、res 资源部署到隔离测试目录；初始化隔离 MySQL/Redis 或测试存储。确认 5207（或指定测试端口）健康检查指向该实例。
3. 在隔离环境运行 CookServerTest1.0.exe。默认 host 为 127.0.0.1、port 为 5207；可用 `--host=127.0.0.1 --port=5207` 覆盖。单请求超时默认 5000 ms，最大响应默认 5 MiB；视频上传专项会将超时提高到至少 30 秒、响应上限提高到 50 MiB。
4. 默认会执行并发压力测试。`--noStress` 只运行功能用例；压力参数为 `--stressThreads=N` 和 `--stressLoops=N`，程序限制最大 256 线程、每线程最多 100000 次。测试账号前缀可用 `--userPrefix=...` 指定。
5. 用例和压力测试都通过、报告成功写入、服务端无崩溃且测试期间没有数据存储错误，才可标记该批通过。失败用例保留日志和测试数据，以准确原因复现后再修复。

报告默认为 CookServerTest1.0.exe 同目录的 CookServerTestReport.txt。不得将报告生成器配置为覆盖需求文档或开发文档。测试服务若连接了真实或含用户数据的存储，先停下并改用隔离环境。

四、边界与后续验收

服务器用例还应逐步补齐：缺失/重复/超大分块、超时和过期 session、越权读取他人上传、失败写盘和磁盘满、上传取消及重启孤儿清理、无效/不支持编码媒体、坏缓存重建、输出尺寸上限、文件同 ID 替换后的缓存失效、并发相同片段和缓存回收、循环/缺失依赖以及资源冲突排程。当前源码用例只覆盖其中一部分；未覆盖项不因报告通过而自动视为验证。

微信客户端人工验证清单：
1. 视频首次从头播放，确认立即只下载首段约 3 秒；播放到 1 秒附近才请求后续 5 秒。
2. 继续播放时，检查在缓存范围剩余约 2 秒时再预取后续 5 秒；最后一段不越过媒体结尾。
3. 第一次完整播放后拖回已缓存区，确认离线或断网时仍可立即 seek；拖到未缓存区域时只请求该片段，加载结束后继续预取。
4. 同视频第二次播放、重复视频、视频文件更新、切换视频、快速连续拖动、缓存空间接近 100 MiB、存储写入失败、弱网超时和下载取消。
5. 逐帧画面方向/颜色、横竖屏和分辨率缩放、音频与画面同步、循环播放、前后台切换、组件复用和长时间播放内存/发热。
6. 不支持 VideoDecoder/WebGL/音频 API 的基础库错误提示；上传进度、失败重试、用户切页取消、超限文件和发布后公开视频播放。

五、2026-09-30历史验证状态

本轮使用 VS2013/MSBuild 12 完成 CookServer 与 CookServerTest 的 Release|x64 构建，退出码均为 0；仅出现第三方 FFmpeg 头文件编码警告。CloudRebuild 的 Python 版本探测没有找到已注册的 Python 3，因此改用已安装的 Python 3.6 直接运行依赖库构建脚本。发布文件时间为本机时间 2026-09-30 04:37（服务端 EXE）、04:37（测试 EXE）；SHA-256：CookServer.exe `B0B5F41074B2F6182601CABF4DFA6454ECF5CA68BFB1011989DEA68A5BB2F208`，CookServerTest1.0.exe `9F8A6B3A0B63157450E3B51D77BA46939897A312C740B62F4D10B34A719A94CE`，HiRedis.dll `3F2920F11226CBB74AFDA3BBEE5F536A0D79D8E8319A6A7CA10192A986DC9837`。common/CookServer/libmysql.dll 与构建依赖文件哈希一致。

测试在隔离目录 `src/temp/CookServerTestIsolation-20260930` 中运行，CookServer 绑定 `127.0.0.1:5207`，连接本次新建的 MySQL 测试数据和独立 Redis 实例，未使用生产库。最终参数为 `--host=127.0.0.1 --port=5207 --timeout=15000 --userPrefix=cook_isolated_20260930_fix2`。CookServerTest 使用独立测试账号前缀，最终结果为 43 项功能用例通过、0 项失败；压力测试 16 线程×50 次，800/800 请求成功，平均 9 ms、最大 33 ms、最小 3 ms、总计 662 ms。测试期间发现并修复了 Windows 文件句柄仍打开导致上传完成/片段发布原子改名失败的问题，以及测试账号相互污染造成的关注和未购买用例前置条件错误；修复后使用最终构建再次完整运行并通过。

语音测试接口通过受支持的降级路径，但本机 Windows SAPI 合成返回 `HRESULT=0x80070005`（拒绝访问），所以不能据此确认实际语音合成成功。CookWx 只做了源代码和配置静态自查，未导入微信开发者工具或真机；媒体解码、声音、seek 命中、页面生命周期和手机性能仍待用户按本节清单验收。压力结果只是 800 次短 HTTP 请求，不代表长时间 soak、上传并发、磁盘满、服务重启恢复或数据库故障恢复已验证。服务端缓存目录总容量和安全回收仍是后续工作。
六、2026-10-08自动化测试续作

保留历史1至43编号，新增44上传参数边界、45重复分块与偏移、46上传会话所有权与取消、47未完成上传不可完成、48单账号并发上传上限、49分段参数边界、50文件Range边界。新用例在独立文件中实现，真实HTTP断言响应状态及内容，不共享成功值。越权用例同时使用有效的第二个测试账号和无效token；取消后完成失败，单用户两个任务满额后第三个失败，取消一个后可以重新申请。
健康检查使用命令行配置端口；--allowDisabledVoice 仅适用于显式关闭语音的隔离环境，实际合成记NOT-RUN。启用Windows SAPI时合成失败必须FAIL；只有明确关闭且指定allowDisabledVoice才可NOT-RUN，不能作为语音测试通过。报告分开统计通过、失败与未执行。
压力任务统一交由CTaskThreadManager，必须完成线程数×循环数全部请求才可通过；任务异常、线程创建失败或请求失败均算失败。单次短压力不代表长时间稳定性。
本轮Release|x64构建成功，目标服务端仍为上次发布版本SHA-256 B0B5F41074B2F6182601CABF4DFA6454ECF5CA68BFB1011989DEA68A5BB2F208。通过CookWxTest的隔离入口实际执行两轮完整服务端测试：每轮50项登记、49项通过、0项失败、1项实际语音合成NOT-RUN（隔离配置TtsProvider=disabled）。后续压力8线程×20次，共160请求，成功160、失败0。最新批次平均9ms、最大29ms、最小1ms、总计222ms。历史批次编号2026-10-08T13-06-19-870Z-34412和2026-10-08T12-58-02-542Z-34364。
发布后第三批复测使用common的测试EXE，默认入口--backend-only --ids=34,36，退出0。历史批次2026-10-08T13-19-09-906Z-30928；仍为49项通过、1项NOT-RUN，压力160/160（平均9ms、最大26ms、最小1ms、总计218ms）。上段统计对应13-06批次。
2026-10-08当时测试EXE已更新common/CookServerTest/CookServerTest1.0.exe，SHA-256 774CCDA877AAB2362C9D6E3CFC6425550D59A3DCFB8260C2C430A7FEAEE3EF8E，配置和业务数据未覆盖。编译/Zi和链接/DEBUG已从构建日志核对；EXE与PDB的CodeView GUID和age一致，当时已归档匹配符号，PDB SHA-256 23B84AED43D07A2467F9994D5E7231D14FA31DEF4E4277CA1297D5BE0D46EC3C。当时服务端EXE未重新发布。
CookWx模拟器自动用例统一见src/CookWxTest/测试文档.txt。官方CLI创建窗口受阻的本轮总报告为blocked，34项客户端用例not-run；不能把服务端或Node契约通过当成模拟器通过。数据库故障、磁盘满、上传过期/全局64任务限制、无效编码、私有媒体读取、并发片段生成、长时间soak等尚未新增完整覆盖，继续保留验收缺口。

2026-10-09 本次测试设计（先登记后实现）：3号语音用例分别合成相同中文文本的女声/男声，验证成功响应、不同缓存键、实际RIFF/WAVE数据与重复请求稳定键；明确关闭语音可NOT-RUN，启用语音时合成失败必须失败。4号预生成队列使用男声，启用真实SAPI时要求实际就绪，并下载声音数据。10号个性化用例扩展已有原步骤和自定义新增步骤实际用时同步、无效步骤不写入、后续排程使用新时长。使用独立MySQL/Redis和候选服务端EXE，先功能后短压力，未运行的模拟器/听感不算通过。

2026-10-09 最终真实回归及发布
数字ID仍为1至50。3号分别合成相同UTF-8中文文本的男女声，验证真实WAVE负载大于1000字节、不同缓存键和重复缓存键稳定；两种性别都检查错位键、路径、非法扩展和非十六进制哈希返回404。4号使用男声预生成且要求所需四项音频实际就绪。10号验证两道菜的原步骤与自定义新增步骤实际用时同步，未知步骤不写入，后续排程自定义17秒/第二道菜19秒确实应用。中文语音测试文本通过宽字符串显式转UTF-8，避免VS2013执行字符集造成无声空WAV。
候选产物批次2026-10-08T16-15-41-898Z-32940：功能50/50通过、0失败、0未执行；8线程×20共160请求成功，平均12ms、最大34ms、最小1ms、总计321ms。发布后由默认入口复制common产物复测，批次2026-10-08T16-17-48-624Z-11248：两轮功能均50/50通过，语音provider=windows_sapi，压力160/160成功、失败0，平均11ms、最大28ms、最小6ms、总计283ms，批次退出0。数据库全新、仅127.0.0.1:15207/MySQL13316/Redis16389，收尾只停止本批持有的进程，runner.lock已释放。
新版CookServerTest1.0.exe SHA-256 765AE0ACFA4A95EDF45EF0FBF17DEA58D40D8B6FABD1A21238A206CC620D8AD5。EXE/PDB GUID及age一致，符号symbols-CookServerTest1.0-20261009-voice.7z，PDB SHA-256 552A5C530E802A3CA03DCE5459E0EE07A126D5862F4A945581746355D2B67C3D。服务端EXE SHA-256 5A8B474DC6B550E946105C1C562F59866B56A3AC777B6A86691611ADB90B925E。用户INI不覆盖。
历史失败结论：2026-10-08T16-03-58-446Z-32892为依赖变体导致候选无法启动；16-10-05-860Z-32664真实检出3号男声GET 404，49通过/1失败，两者均不能算通过。已修正后再跑上述通过批次。实际听感、远端Windows声音安装、模拟器触摸和长时间soak仍待验收。

2026-10-09 提交前清理：按用户要求删除本轮原始报告、日志、临时测试数据库/运行副本、构建中间文件、一次性脚本、发布前备份及CookWxTest的node_modules下载依赖。上文批次号为历史标识，必要测试结论和产物哈希已摘录于本文，原始文件已清理。正式测试源码、测试文档、发布EXE和匹配符号包保留；报告、构建目录及本地符号包不提交Git。当前工作笔记保留在本机并忽略，流程尚有真实微信界面验收待完成。CookWxTest保留package.json及package-lock.json，运行测试.cmd可重新安装依赖并生成新的隔离数据和报告。

2026-10-09 个人媒体列表真实回归与发布
保留1至50编号，新增CookServerTestFeedCases独立头源文件实现51至53。51复用真实上传并发布的未挂菜谱视频，检查created仅返回当前作者；第二账号无作品，即使伪造userId也为空，无效token返回401。52用第二账号将素材视频与关联菜谱双收藏，collection始终只有一个视频；取消任意一侧仍保留另一侧，全部取消后为空；原favorite只看直接视频收藏。53检查count=1、feed_前缀及重复excludeIds、耗尽不回填、不重置看过记录，已看视频仍在收藏内。51至53共享本轮声明的隔离素材及独立第二账号，非生产数据。压力轮询保留原八种路由并加入created/collection，8线程各20次完成全部160请求。
受限运行批次2026-10-09T08-25-44-453Z-11172：52通过、1失败，失败为3号Windows SAPI HRESULT=0x80045040，不能算全量通过；新增51至53及160次压力均通过。正常Windows权限环境复测2026-10-09T08-27-00-314Z-28320：53/53通过、0未执行，真实男女声通过，160/160压力成功。最终构建批次2026-10-09T08-31-16-808Z-27828：53/53通过、0失败、0未执行；160/160并发成功，平均9ms、最大28ms、最小1ms、总计232ms。全部使用新建数据库、127.0.0.1:15207/MySQL13316/Redis16389，收尾仅停止本批持有进程。
最终服务端SHA-256 92DFD78FE48DCBE4747D02DB7AE55E0F11B1634B81B69477C802A4E976F552BC；最终测试EXE SHA-256 0A7461F9AC07EF6800B9DDC178949F147A0AC5D28DB70F933E1A508C9D6FD743，均已同步common。匹配PDB GUID/age核对通过，服务端724AB4F1-2F8A-492F-AE8B-68C89C8D771E/3，测试EF75C2ED-FF1A-486F-9E23-0741B28BC67B/6；新mine符号包只保存变化EXE的PDB，未变依赖仍关联旧voice符号包。
CookWx实际封面尺寸和触摸验收见src/CookWxTest/测试文档.txt；服务端与Node通过不能替代微信GUI。当前仍未完整覆盖长时间稳定性、图片带声作品发布、服务器磁盘配额及故障恢复。

2026-10-10 菜单、公开主页、私信与真实图片回归及发布
VS2013/MSBuild12 Release|x64构建CookServer和CookServerTest成功，采用最终候选EXE和本次重新构建的HiRedis.dll。此前仅使用旧发布DLL的结果不充当本次完整包验证。最终批次2026-10-09T16-19-20-299Z-27512（本地时间2026-10-10）：62/62功能通过、0失败、0未执行，包括真实Windows SAPI男女声合成。短压力8线程×20次全部160/160成功，0失败，平均11ms、最大33ms、最小2ms、总270ms；轮询范围增加公开profile/feed、本人fans。短测不代表长期稳定或媒体并发容量上限。
新增54至62的实际HTTP断言覆盖菜单归属/购买解耦与幂等扣款、免费移除墓碑和已购禁止移除、查看置顶、公开字段白名单、未知用户/伪造身份/私人模式拒绝、互关自动好友和取消、单向免打扰/双向历史/越权已读隔离、真实原视频及poster、全部7份克数/短标题/普通voiceText、新输入边界和真实PNG上传绑定。62实际生成1×1PNG并逐字节核对公开图片，2×1图片、假JPEG、超限、他人引用和未发布读取被拒绝；GDI+验证在账户锁外，不依赖随包FFmpeg缺失的PNG解码器。
CookWxTest 44号批次2026-10-09T15-58-12-989Z-32040实际通过，16-04-55批次再度通过。等待快照写入隔离MySQL后终止并重启本批CookServer与无RDB/AOF的Redis，检查Redis数据目录为空且进程已更换，再用新登录核对菜单顺序/移除墓碑/未购权限/钱包/好友/已读消息。首轮redis-cli进程EPERM与后续FLUSHDB超时均属失败尝试，未计通过；改为持有进程句柄的Redis冷启动，正式44号采用该路径。仅连接127.0.0.1:15207、MySQL13316、Redis16389，不操作生产存储。
最终发布common/CookServer/CookServer1.0.exe SHA-256 D359B3449759A92C8C723B0AE1AC69FADD4E3AB1BBCB6B632DC102933FF8E42B；HiRedis.dll 38801AB5E78EA3ED5CF3A9A7D760030375A94C86DA77230A58979AD6A5BCDE44；common/CookServerTest/CookServerTest1.0.exe 35AC309E1817DA15260888D3197E82EE0B30CCECDFB5AE690FCCD19D526EBEFE。发布后逐文件与被测候选哈希一致；同时更新7份菜谱JSON，保留原INI、业务数据、视频和libmysql.dll。后者与lib依赖一致，SHA-256 EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD。
PE RSDS与PDB GUID/age已独立匹配：服务端C6B5B1B0-9399-4C44-9E72-350E0292EA24/7，测试F51DC5C6-9143-4647-AF82-1692EA719F7C/6，HiRedis 6D870CAB-91FC-46BF-B08F-0632E4620A43/2。对应PDB SHA-256分别852D27CE15A9E0EB1B737EC308E23A06B79D04F8A1BDCF1AF6E1FAC1C74CF951、E4B68FDEF8BDFBFE6AC4AE43EAC40F1087934905C1F98C504880F1396F6F0B32、8C6065B8A0A62597D1BFD1C112519BBE564D1D75024D5BD2AEDB6A9899DA400B。两个menu-social符号7z包极限压缩、完整性及解压哈希核对通过，服务端包含应用和HiRedis PDB，测试包含测试PDB。libmysql为供应DLL未找到对应PDB，部分静态依赖仍有LNK4099，不能宣称第三方符号完整。dumpbin确认应用没有Semaphore.dll依赖，仅新增Windows自带gdiplus.dll，不需另装图片组件。
客户端辅助最终123/123通过，官方正式/插桩WXML和WXSS编译通过；模拟器元素查询超时，0项完整GUI通过，不以服务端、Node或编译结果替代。完整触摸/布局/发布选图和手机性能仍由用户验收；正式工具已恢复src/CookWx。本轮必要结果摘录到正式文档，原始报告、测试副本/数据库、下载依赖及一次性脚本按用户此前清理要求删除，发布程序、资源、正式测试源码/锁文件与本机符号保留。现行仓库规则禁止.gitignore，保留的符号包和工作笔记不再隐藏，由用户决定是否提交。

历史发布版验证（2026-10-10，当时替代此前发布哈希）
最终候选批次2026-10-10T03-02-46-772Z-20988：真实CookServerTest退出0，66项全部PASS、0未执行；Windows中文男女声实际合成通过。8线程每线程20次请求，160成功/0失败，平均8ms、最大27ms、最小0ms、总212ms。最小耗时统计改为首个请求初始化，0ms测量不再被后续正值错误覆盖。仅为短HTTP压力，非长期/媒体容量验证。
最终冷启动批次见CookWxTest文档：轮询MySQL实际快照写入后终止本批CookServer与Redis，确认无RDB/AOF文件，启动新进程并重新登录；简介、步骤插入顺序、实际排程依赖及旧菜单/钱包/好友/已读均恢复。生产数据未参与测试。首次65/66批次仅因为用例误读不存在的timeline.shortId，改为真实完整id后通过；SDKGUI错误另记，不计通过。
CookServer1.0.exe SHA-256 1A18A518462E7B2574D660D534C18E3E6C4CDEFBECB9FCBDED373DC10C90F29C；HiRedis.dll 20152FE245C4357A17093005FA1FF649F70C64C0EAF3B169D261805FF6C9C06D；CookServerTest1.0.exe A78C70A2BF50179571D2CDE52CB5CFA930605AFE59B5F459136F4CA38AECE287。发布目标与最终被测候选逐文件一致，原INI/数据/视频和libmysql.dll未覆盖。
PE RSDS原始GUID字节/age与PDB逐一匹配：Server d7647ef6aa60cb47874a3f51294d216d/3，Test 9019afc631f74c489efd9e03219da9d8/4，HiRedis 8a3010fd5f33b74a926f328e443c0f5b/1。PDB SHA-256：Server 7DE66A8C79E22DF4B1D2F5369A95B9BA28B5ED021324511A40E9454BBE79A815；Test 3D9ED908584CF15270CD460D08BA76D9454681EF6803F20D126C06F486D47038；HiRedis 6DC066CE03D5C56DFFE4BA9DC8319524DF19EC8153CB54A5C1AC4898E26A4B2F。ui-refine服务端7z包含匹配应用/DLL PDB、本次14个包装静态库编译PDB和应用/DLL编译PDB；测试7z包含匹配测试PDB及编译PDB。两包极限压缩、完整性及解压逐文件哈希确认；未找到libmysql等供应商对应PDB，不宣称第三方完整符号。dumpbin仅依赖已有HiRedis和Windows系统DLL，无额外安装组件。
客户端Node137/137、0失败/取消/跳过（批次selfcheck-2026-10-10T03-08-35-316Z-23936，3151.4035ms）；官方20+20 WXML及23 WXSS编译通过。真实GUI45号仍失败，布局、原生箭头/底栏触摸、真机声音/性能需用户验收。测试报告、下载依赖、测试库/副本及本轮Cook编译中间文件在结论归档后清理，源码/锁文件/发布程序及忽略的本地符号包保留。

2026-10-12 作者编辑设计（70至72，编号追加）
70真实作者读取原始菜谱，保存标题/说明/时长并同步短标题语音，保留价格、作者、依赖、资源、安全及媒体字段；返回新版本，重复旧版本拒绝。71两个有效账号交叉读取/修改拒绝，九字标题、负时长、超过86400秒、重复/缺失/未知步骤和错误字段类型拒绝，原菜谱与版本不变。72qmzdc可以更新自己的内置菜谱，普通用户不能编辑；更新后系统身份和购买状态保留，catalog只有一行，恢复原步骤并验证。同步持久化失败应恢复旧快照，原始菜谱与个性化分开。测试仅在本批隔离库，另检查空Redis下MySQL实际冷恢复；旧common产物不作为本次通过证据。

2026-10-12播放与步骤编辑历史发布记录（已由下方定价发布替代）
批次2026-10-12T04-23-49-389Z-12904使用最终Release|x64候选及common保留DLL，真实CookServerTest退出0，72/72通过、0失败、0未执行；Windows SAPI男女声真实合成通过。8线程×20次短压力160/160成功，失败0，平均13ms、最大31ms、最小0ms、总309ms。52号另实际读取MySQL快照，停止本批服务与无RDB/AOF的Redis、冷启动新进程，核对作者步骤名/说明/时长/版本、系统身份、价格与依赖、目录无重复及个性化独立保存，旧版本修改拒绝。
51号批次2026-10-12T04-38-07-679Z-17304再次通过，覆盖旧system整体迁移、原管理员ID/会话/头像/私信/个性化/幂等关系、多次空Redis冷启动及冲突拒绝而不覆盖。仅连接127.0.0.1的15207/13316/16389隔离服务，收尾只停止本批持有进程。Windows终止子进程不作为优雅退出验证。
最终发布common/CookServer/CookServer1.0.exe SHA-256 5DDE4A0F5CD87A67148CF4211F8103A5FB855A42378BF354DAF42B8F8206372B；common/CookServerTest/CookServerTest1.0.exe SHA-256 3C9343E4C3FB155BDBA794AD29ECF53B1ED515574EBBACAC141CA896BFA847B0。INI、全部资源及业务数据未覆盖；HiRedis.dll保持20152FE245C4357A17093005FA1FF649F70C64C0EAF3B169D261805FF6C9C06D，libmysql.dll保持EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD。发布后批次2026-10-12T04-41-47-916Z-20512使用common实际组合复制到隔离目录，健康200、qmzdc登录和作者读取接口通过。
EXE RSDS/PDB原始GUID与age匹配：Server 86a6361a04fb084a8409f0ed570ae650/1，Test 7883899555330d40a3ba82655ca42736/3。PDB SHA-256分别8ACC505733F9DD544CA6799060A683FC3A5EEEFA4329DFC2174E0D3942CF75B3、24E0167088B1341ADDBE90F6A3FC517283FFBCE2E96FC6DE64B8449081DF327C。新playback-creation两个7z只归档变化EXE的链接PDB，极限压缩、完整性与解压哈希一致；未变HiRedis的旧匹配PDB仍关联symbols-CookServer1.0-20261010-ui-refine.7z，并与实际DLL再次匹配。供应商及缺失静态编译符号不宣称完整。
失败尝试如实保留结论：04-21批次70/71失败来自测试素材ingredient.amount错误写100g，现有校验要求克；修正为100克后以上最终72项全部通过。客户端180/180与官方语法结果见src/CookWxTest/测试文档.txt，不代替真实手机。持久化故障注入、长期压力、媒体并发容量及真实手机验收仍未完成。本轮报告/隔离库/下载依赖/构建中间文件在结论摘录后清理，正式源码、锁文件、发布EXE和匹配符号保留；不创建任何Git忽略或属性文件。

创作定价与版本兼容测试设计（2026-10-12）
新增73验证作者免费/金币/元宝切换、正整数定价边界、非法类型/金额/不完整字段拒绝且版本和数据不变、购买者权益保留；74验证qmzdc把内置免费菜改为收费后，新用户目录不自动授予拥有和菜单，作者仍有完整步骤且目录不重复，恢复原定价。52冷重启恢复同时核对价格类型、金额与兼容priceCoins，原始步骤与个性化保持隔离。只在新建测试库操作，不修改线上菜谱；线上仅检查登录与接口可用性。

创作定价最终验证与当前发布（2026-10-12）
最终候选批次2026-10-12T05-59-17-241Z-26532：CookServerTest Release|x64退出0，74/74通过，0失败/未执行，真实Windows SAPI男女声通过；8线程×20请求160/160成功，平均11ms、最大34ms、最小0ms、总331ms。新增73验证三种计价、收费1与2147483647边界、14种非法/缺失/非整数/溢出字段拒绝、不改变旧版本、旧客户端不传定价保留原价；74验证qmzdc原始步骤完整、系统免费改收费不自动授予新账号菜单/拥有、已有购买者改币种仍保留使用权，并恢复原菜。
52号实际MySQL快照、空Redis和新进程冷启动恢复元宝29、兼容金币0以及步骤/版本/系统身份/个性化；冷启动后另注册新用户，再查目录验证收费菜未自动加入且不拥有。51号最终候选批次2026-10-12T05-59-54-485Z-26568旧system迁移与全部存储关系再次通过。仅使用127.0.0.1的15207/13316/16389及本批进程/目录，没有修改线上菜谱。
当前common/CookServer/CookServer1.0.exe SHA-256 CA00C37FEBDB569873CFA7144655FEA0BF5E866802853E74B3E46FFC828E401E；common/CookServerTest/CookServerTest1.0.exe SHA-256 1E4A5A3B6B3DE2671EBAF98B301171F8BC966BA19030EC34B07243A3AD66F7DB，逐一等于最终被测候选。保留HiRedis.dll 20152FE245C4357A17093005FA1FF649F70C64C0EAF3B169D261805FF6C9C06D、libmysql.dll EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD、原INI、资源、视频和业务数据。发布后批次2026-10-12T06-04-29-047Z-25480从common复制实际组合到新隔离库，健康200、qmzdc详情和真实元宝定价保存通过，收尾仅停止本批进程。
EXE RSDS与PDB原始GUID/age：Server 18e6408738041942a1497d09a991236b/2，Test 9c2ae19e51ebd0478d6cfab079fb74ef/2；PDB SHA-256分别C4098BD2FBC61841144DF6CF28E3DE69082BA756EF717B013DAE61DBD7CFD52A、4BED8E7ACA714A62680B7D0985C3CF8C37B5894B16F0EFEB4CE1D8CAC88C2D54。两个creation-pricing符号包只保存变化EXE的链接PDB，极限7z、完整性和解压哈希确认；保留旧符号包，未变HiRedis仍关联ui-refine的原匹配PDB并再次与实际DLL匹配。不宣称供应商及静态库编译符号完整。
客户端最终184项契约回归与官方语法编译通过，真实微信界面仍由用户验证。升级需将本版common/CookServer复制到服务器，保留原配置/持久数据并重启CookServer1.0.exe，无新安装组件。报告、隔离库、下载依赖及本轮构建文件在结论摘录后清理；Windows子进程终止不作为优雅退出验证，持久化失败注入及长期压力仍未完成。

作者步骤结构编辑测试设计（2026-10-12）
新增75至77号：新版完整步骤列表支持原步骤排序/删除、规范新增ID及类型，保存后读取顺序与真实排程一致；空列表/超过256/重复及跨菜谱ID/错误布尔与版本/越权拒绝且旧快照不变，危险后台保持守候。新增与删除重建无环有效依赖，原有资源与安全属性保留；已有个性化有效时长、禁用与新增步骤重排至新原始步骤顺序，删除项清理、冲突及重建失败拒绝，保存失败回滚共同快照。52扩展MySQL及空Redis冷恢复结构和定价。测试仅写本批隔离库，不操作线上菜谱。

创作步骤结构本版最终验证与发布（2026-10-12）
MSBuild12 Release|x64两工程退出0；服务端1条既有供应商FFmpeg头C4819警告、0错误，测试0错误/0警告；实际命令记录含/O2、/Zi与/DEBUG。候选批次2026-10-12T07-23-11-827Z-21852：功能77/77通过、0失败/未执行，包括真实Windows SAPI男女声；8线程×20请求160/160成功，失败0，平均8ms、最大29ms、最小0ms、总199ms，短HTTP压力不代表长期或媒体容量。
75先重排并新增，再删除原步骤及更改前后台，核对实际返回顺序、原灶台资源、危险后台watch/不可离厨和真实排程时刻；76九类空/超量/重复/跨菜谱/非法新ID/布尔类型/版本类型及范围/旧版本拒绝，加另一作者越权拒绝，旧版本不变；77实际保存个性化并创建分享，作者重排和新增后个人时长/禁用/新增/完整顺序仍有效，原始步骤ID与个人新增ID冲突拒绝并保留旧版本。原70至74也全部通过，旧协议保持原顺序与价格兼容。
52在真实MySQL读取快照后停止本批服务与无持久文件的Redis，冷启动新进程，完整核对新增/删除/顺序/性质/排程依赖、标题说明用时、定价、系统身份和版本；个人47秒覆盖仍独立保留，新注册账号不能自动取得改收费菜的菜单/拥有，旧版本仍拒绝。51另用全新隔离环境，批次2026-10-12T07-24-44-489Z-28400通过旧system整体迁移、三角色、旧session/头像69字节/作品/关注/私信/个性化/幂等恢复、重复冷启动与账号冲突拒绝覆盖。所有操作只在隔离本地库，无线上菜谱或数据库修改。
已发布common/CookServer/CookServer1.0.exe SHA-256 FA1AED17461C1672280686645BB6B394F95C684578E79E0B1247F83A49BABD44；common/CookServerTest/CookServerTest1.0.exe 3F786F5F44C694FED715E0DF7462B1368F754A83BDF15CB3F6838C39D42DE8BE，均与本批最终被测候选相同。保留HiRedis.dll 20152FE245C4357A17093005FA1FF649F70C64C0EAF3B169D261805FF6C9C06D、libmysql.dll EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD、CookServer.ini F85A17BC1998B09EE57C98E60D241E91D1BEF997DAB4CB8E4AD6D6FD47D9ABF0及原资源/视频/业务数据。发布后实际common组合批次2026-10-12T07-27-13-689Z-27052再次健康200、qmzdc作者接口和52完整结构冷恢复通过，全部本批子进程随后停止；Windows终止不作为优雅退出验证。
EXE RSDS与匹配PDB原始GUID/age：Server b639d55716a73644882f76d0bad94712/1，Test 52abbcc55de53c4882ac6b7b204d62de/1；PDB SHA-256分别9C2B28E5F308321582B1DAA2F3FCC7F8B7B3219FD5DBE4B3618EFE3A99D494B5、3B3D8A93F5F2DA75745F83E8771D733054706E3275C9ACF4D4BE4FD79ACAB94C。新symbols-CookServer1.0-20261012-creation-layout.7z及对应Test包仅保存变化EXE的链接PDB，7z极限压缩/完整性/解压哈希均确认；未变HiRedis仍关联ui-refine旧匹配PDB，已与实际DLL再次核对GUID 8a3010fd5f33b74a926f328e443c0f5b/age1及PDB哈希6DC066CE03D5C56DFFE4BA9DC8319524DF19EC8153CB54A5C1AC4898E26A4B2F。供应商和静态编译符号缺口不宣称完整，旧包保留。
客户端192项契约回归及官方WXML/WXSS编译通过，但本轮未跑模拟器GUI/真机渲染与手势；人工验收清单见src/CookWxTest/测试文档.txt。前后端需配套更新，无新DLL/配置项/手工SQL。结果摘录后清理本轮报告、隔离库、node_modules及归属明确的构建中间文件，保留源码/配置/锁文件和正式发布符号，不创建.gitignore或.gitattributes。

资源分离与付费审核本轮测试设计（2026-10-12）
在原1至77之外追加稳定数字ID：78免费立即发布及金币/元宝进入统一队列；79审核通过后真实公开/购买/排程，新提交前旧版继续服务；80不通过原因及作者反馈，越权、错误结果/字段拒绝；81版本标识、价格/步骤差异、历史回放及前次通过原值；82普通每日5种菜与3次修改边界、无变化幂等及非法不扣额度；83两个管理员同时通过/不通过，恰好一个实际成功且最终结果/审核员/处理时间唯一；84前后视频/图片引用保留、待审文件访问隔离与旧版媒体持续可用；85新待审版本替代旧项、旧页决定拒绝及历史处理时间排序；86存储根路径/旧路径兼容、迁移冲突/重复启动、程序替换后的资源读取。复用真实HTTP与独立数据库，不改生产MySQL或伪造页面成功。相关短并发、审核竞争及冷重启另登记明确次数；跨卷实际迁移逐文件比对哈希，源删除仅在验证目标完整后。旧付费用例按新规则先走真实审核，不用放宽断言、关闭审核来制造通过。


2026-10-12外部资源与审核本轮验证
最终候选Release|x64：CookServerTest 86/86功能通过、0失败/未执行，真实Windows SAPI用例通过；8线程×20请求压力160/160、0失败。CookWxTest 54号两个真实管理员24个相反决定仅1次成功；5菜/3改、无变化不扣次、旧通过版保留、历史价格/媒体/拒绝原因、私有封面缓存与片段权限、MySQL故障提交和审核回滚、恢复及空Redis冷启动通过。以前日额度索引快照构造日切边界，不修改Windows时间。53号验证资源离开程序目录、修改时间保持、替换整个程序目录后媒体仍读取一致；52号结构/定价/个性化分离冷恢复通过。客户端196/196自查及官方24+24 WXML、30 WXSS编译通过；没有声称本版模拟器/手机触摸、六标签布局与媒体播放已验收。
服务端EXE 43B794A925A467ED37DFAE5B3C4DCC879028E00FF989E935DE60474D86890B17；测试EXE E6ACD9F2AFAF2FEB4B41CC5E31F6162D81125BDC565FB0038A294A8A2D5C97C1。对应PDB分别26B8411599F6523EB174880DD8D42FC3EA7A7953A74CE24AF75B0B4BA2A27F9C、B135533085E32445A0810335519248BCA3A8EA6BA91624C2F95E2CA037F4CDB3，GUID/age 4373b6a3d4086142b5a7a000c6cf4670/12 与 573395bb27ef2742aae7232279fcf290/6。symbols-*20261012-moderation-final.7z包含新EXE链接PDB并已解压比对，未变HiRedis PDB仍关联20261010-ui-refine旧包，不能使用本轮失败DLL构建的PDB代替。运行使用独立MySQL/Redis及副本，不触及正式数据库；测试设计78至86保持稳定编号。发布后还须使用common实际组合复核。

上一批审核版发布复核：规范格式/接口注释自查后重新编译，最终EXE再次通过86项和160请求压力、54/53/52隔离验证。51号旧系统身份、历史基线/差异、三角色与冲突拒绝覆盖通过；冲突测试完成后恢复本批安全快照与服务，允许后续用例继续执行。common实际EXE/原DLL组合的外部资源与旧身份冷恢复已复核，候选/发布哈希一致。本机14项正式资源共139116279字节逐项SHA-256与文件时间验证后迁到C:\CookServerRes；资源清单仅是临时核验材料。测试生成的报告、依赖、构建缓存在结果写入正式文档后清理，保留其他工程的工作材料。

资源层级回归设计：复用CookWxTest 53号真实隔离服务，检查旧程序res自动迁到外部recipes/video、旧外部res再次迁移、旧res/video相对地址及新旧程序绝对地址冷恢复，字节与mtime保持一致、重复启动不重建res；冲突文件阻止HTTP且两份文件与MySQL均不被覆盖；更换程序目录后媒体仍可读取。CookServerTest新增--resourceRoot=<只读素材根>，视频素材优先video/cook_000001.mp4，兼容旧res/video；瞬时86项由36号完整带短压力批次回归，测试均使用独立MySQL/Redis。

资源层级本轮验证（2026-10-12）：候选批次2026-10-12T15-03-09-729Z-27428的CookServerTest功能86/86、未执行0，8线程×20短压力160/160、失败0；发布组合批次2026-10-12T15-07-18-828Z-26568的53号旧程序/旧外部res迁移、3种历史路径冷恢复、缓存URL不变、冲突和目录链接拒绝、程序目录替换均通过。资源实际14文件共139116279字节逐项SHA-256与创建/修改时间验证后放到C:\CookServerRes根下recipes/video，旧空res已移除。没有修改正式数据库或新增运行DLL，本轮不涉及小程序页面。结果归档到正式文档后清理本轮隔离副本、报告与构建中间文件。
本轮发布：CookServer1.0.exe SHA-256 D733CC1E87239446FF9309E4483F34D1F8A6A9AAD4391D221B2102932474567F，CookServerTest1.0.exe EA0335062B8BD87852742AD8F3C6F7A9653AA1F75B2C06ECA3A0D2241F9412EC。链接PDB分别CB8A7A26AB2884400889F2F2C7ECF8993F692C9264B677A8E3D831BB55DBF8DE、C8EDF638920EBC6BAB1DECE84B007E319F3DC17CB01EB0F76FAB788A7C47F6F5；RSDS/PDB GUID/age分别1743f0421b5bb6468a43ed07b1e8535e/1、cabb3c5c5045424eaf0c08620d56eeaa/1。symbols-CookServer1.0-20261012-resource-root-flat.7z与symbols-CookServerTest1.0-20261012-resource-root-flat.7z已核对身份、7z极限压缩、完整性和解压字节，旧包保留，未变HiRedis仍使用旧匹配符号。

2026-10-16本轮最终交付：独立HTTP视频、身份容错及合并发布目录
构建：VS2013/v120 Windows x64 Release，库使用隔离静态SDK，未修改Account或底层网关库。视频HTTP为同一个CookServer1.0.exe的内部子进程模式，进程独立，不需要另启动服务程序。源码仍保留CookServer/CookServerTest两个工程；发布目录统一common/CookServer，原common/CookServerTest三项内容核对后合并/替换，历史测试说明已合并到本文。当前需求、开发、测试三篇说明均在此目录。
定位：原默认路径仍需经网关下载/校验本地MP4片段及切换原生源，服务端生成片段、封面又与业务共用串行执行者，确有排队和数据竞争带宽的条件；没有取得公网带宽使用记录，不能断言物理带宽已被占满。身份层发现ACCOUNT_INVALID协议异常被当作注销、业务401无条件清除已核验登录、写请求超时后自动重放，已修正。没有伪造身份、余额或取消权威会话替换规则；尚未在用户手机上复现并唯一归因其原始“非法用户”现场。
本轮通过：CookServerTest登记88项，87通过、0失败、1未执行（隔离语音明确disabled，语音合成NOT-RUN）；8线程×20短压力160/160成功。新增地址授权/复用、直连HTTP与原媒体字节一致、溢出Range拒绝及不暴露业务API两项C++用例。
独立HTTP实测9组通过，发布后从common实际EXE和依赖再跑9/9：HEAD/完整GET、精确中间/尾部/开放范围、416/整数溢出/多Range、ETag及If-Range、过期/伪造/越界路径、16并发×10轮随机定位、提前断开/慢头回收及正常退出。本批合成文件16MiB+127字节，逐范围比对实际字节。
真实生产Wasm及TCP结合隔离MySQL/Redis/AccountServer/单个正式网关通过：注册、登录、普通VIP0、原菜谱、请求取消、前后台恢复及手机会话替换。新增8路并发HTTP读取的同时重复“我的”五类网关请求，32次512KiB范围读取共16MiB全部成功且在线身份保持normal；本机首字节约8至17ms，单请求完成约48至64ms，只作为本机链路记录，不代表公网或手机结果。正常停止后，以及强杀本批CookServer父进程后，HTTP子PID均实际结束。
官方微信开发者工具批次通过真实WXWebAssembly/wx.TCPSocket账号、我的页面普通VIP0、原生HTTP视频连续播放和三次进度拖拽，随后我的页面保持登录。三次定位确认耗时如下；观察的是官方video实际timeupdate/seek对应时间，不充当Canvas逐帧解码证据。
目标79.649s，实际79.649s，确认708ms。
目标19.912s，实际19.912s，确认317ms。
目标53.100s，实际53.100s，确认112ms。
最终客户端又补了旧src回调过滤、失败后一次点击重试及恢复定位时钟保护。Node完整自查217/217通过，包含这些回归；随后完整GUI复跑在工具App.enableLog超时，尚未进入播放验收，不把该批标为通过。此前成功GUI批次保留为原生HTTP主路径证据，最终补丁的GUI复跑仍未完成。初次CLI被沙盒阻止访问用户目录.cli，获准在工具正常权限运行后已成功完成上述GUI批次。
未覆盖：手机公网及正式上传版本、HTTPS域名/证书和微信合法域名、长时弱网/多用户容量、真实音画同步；本轮没有更换或测试男女声。新播放器不再自行保存分片，有限存储下的永久离线缓存不作承诺。
部署：更新本目录程序并保留服务器既有INI及C:\CookServerRes/MySQL/Redis数据；新增[VideoHttp]默认5208，其他业务端口不变。直连HTTP需开放5208；当前用户尚无HTTPS域名，正式使用应配视频HTTPS域名/证书/平台合法域名并填PublicBaseUrl，代理保留Range/206/416，不整体缓冲MP4。无需安装Python、Node或额外视频运行库。
发布校验：PE依赖闭包、EXE/DLL与PDB GUID+age匹配、7z极限压缩及解压逐字节校验均通过；HiRedis与原libmysql字节保持不变，语音程序未改。新符号包含CookServer、CookServerTest、HiRedis及原CookOfflineVoice的匹配PDB。没有在common交付报告、临时数据库、视频副本或未压缩PDB。
CookServer1.0.exe SHA256 D74519B7FD371E16C069359719ECA8872634A47E8E7920F3537655277140F8CC
CookServerTest1.0.exe SHA256 480C005A27EDA19B0403F8493D006243598036FB577F9663E1C9B0474F7D2611
HiRedis.dll SHA256 67D083FB73E6FC76FDD2E1BF536F890BB9B463D7C29D1AFCCE26FA956CEE49FB
libmysql.dll SHA256 EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
symbols-CookServer-20261016-native-http-final.7z SHA256 BD46B2008EAF00B9089986EED6C7E3EB71039D9B2B650C5BFC5C18E9D484C26C
最终追加：新用例只追加为87、88，既有1至86编号不变。最终两程序重新构建后隔离联调再次通过87功能/1语音未执行、160/160短压力、HTTP与网关并发及强杀父进程收敛；地址续期不提前删除旧能力。客户端另补业务401不注销、网关写操作不重放、只读有限重试三项行为测试，最终Node自查217/217。原始报告与临时数据库的事实已归档，清理本轮生成文件不改变上述范围。
2026-10-16 网关请求CTask并发修正（执行前用例设计）
新增服务端网关测试复用CookWxTest的真实Wasm/TCP、CookServer、AccountServer及隔离MySQL/Redis环境；受控TTS由CookServerTest/CookServerTest/voice_fixture.js生成WAV，先报告开始，再等待测试释放，不依靠随机延迟判定。
89 语音隔离：两个未缓存语音任务均确实开始并保持未完成，此期间同用户账户、菜谱、排程及视频地址请求必须在释放语音之前完成；音频成功后校验WAV文件。
90 身份隔离：两个真实不同账户并发访问账户/菜单、修改简介及读取私有资料，所有响应必须属于各自UID，不串昵称或余额；同账户相反写操作保持接纳顺序。
91 取消与断代：取消正在合成及尚在排队的语音；已排队取消项不得启动外部进程；新请求正常，断线恢复使用同一账户新代次，旧结果不能污染新会话。
92 关闭收敛：受控语音仍未释放时正常停止本测试CookServer，必须退出并回收其外部命令及HTTP子进程，不等待语音正常完成。
93 媒体并行回归：多个同视频片段/封面并发请求，返回片段时轴、MP4/JPEG及独立HTTP Range字节必须正确，慢媒体不阻塞普通账户读。
本轮选择：Release x64；以上受影响并发/生命周期检查、既有CookServerTest功能及8×20短并发回归、CookWx静态自查；不把Node宿主称为微信手机实测。新增检查须先能在旧发布程序检出89号阻塞，再在新构建验证。

2026-10-16 有限CTask与HTTP音视频本轮最终验证及发布（覆盖此前执行前设计）
旧版定位：受控TTS已经实际启动且等待释放时，旧common程序的账户查询超时（RPC -9）；不是用随机sleep推断串行。新版本回调仅复制必要参数并提交有限CTask，普通业务、语音和媒体使用固定分组；账户身份为每次请求独立上下文，取消和旧连接代次结果不会写入当前会话。
最终候选与发布字节一致：CookServerTest登记88项，87通过、0失败、1未执行（该批明确禁用语音）；8线程×20请求压力160/160通过。真实Wasm/TCP、隔离AccountServer/MySQL/Redis与网关测试宿主回归通过：实际注册登录及VIP0、请求取消、恢复、会话替换，32次512KiB HTTP读取共16MiB并发期间“我的”请求身份保持正确。上述语音未执行不计通过，真实男女声另见下段。
追加外部用例89至93全部通过（不冒称C++ Runner新增了5项）：两项受控合成确实并行等待，账户/菜谱/排程/视频地址组合415.81ms完成；两真实账户4轮并发私有状态隔离；排队/运行取消及断代、同片段/封面并发字节校验、仍有未释放合成时615.40ms停止Cook父进程并回收HTTP及外部命令进程。接纳与返回均使用真实网络，不直接赋登录身份。
传输对照：相同32,044字节WAV经本地HTTP为7.83ms，经兼容网关文件流319.22ms，两份内容逐字节相同。该对照说明旧文件路径有额外传输开销，不能用它断言公网带宽占满。测试不把正文送进父子IPC；父进程只接收音频状态、audioKey、字节数和地址。
真实语音在正常Windows用户环境通过：离线男声141,194字节/24kHz，冷准备5286.69ms，缓存准备127.70ms，HTTP首字节8.40ms、完整22.10ms；Windows SAPI女声120,366字节/16kHz，冷准备215.15ms，缓存准备134.62ms，HTTP首字节6.87ms、完整17.82ms。均为HTTP子进程真实生成、客户端实际HTTP下载及本地缓存复用；无base64媒体IPC或额外文件副本。男声冷合成约5.3秒为真实剩余成本，HTTP不会消除模型加载/合成耗时。
失败事实：首次受限测试用户中的SAPI女声返回0x80045040，SDK定义为SPERR_INVALID_REGISTRY_KEY；在正常Windows用户上下文重跑同一程序/独立测试数据后两音色通过，未修改声库或把失败声称为通过。受控夹具最初的中文Node路径和Promise判定错误也在修正夹具后重跑，最终89至93全通过。
HTTP最终候选11/11，发布到common后再用正式目录EXE/DLL独立复测11/11：HEAD/GET、单Range含开放/尾部、416/整数溢出/多Range、ETag/If-Range、过期伪造和根外路径拒绝、16客户端×10轮随机拖动精确字节、提前断开/慢连接、音频WAV MIME和能力类型隔离、分段请求头背压、正常停止。Node客户端完整自查219/219，无失败/跳过；新增HTTP音频并发合并、旧文件流不调用、失败不假缓存及复用原地址重试。
复测批次：threading-deploy-candidate（v3-smoke-1792164714353-30428）；regression-test-node（v3-smoke-1792164552059-32164）；real-voice-user-session（v3-smoke-1792164492214-29904）；发布HTTP video-http-1792164964396-32512；selfcheck-2026-10-16T15-32-05-085Z-24720。原始报告、隔离数据库、副本和构建中间产物归档事实后清理，不作为交付内容；保留可重复运行的源代码测试。
发布只选择CookServer产品，源码保留CookServer/CookServerTest，发布统一common/CookServer。EXE与本轮HiRedis隔离构建的PDB逐项GUID/age匹配，依赖闭包及符号7z完整性/解压字节一致；HiRedis随本轮SDK重建，libmysql仍是原件，voice-runtime程序及模型未改。AccountServer、Account和底层网关源码及正式发布目录均未改，测试只使用它们的隔离构建/副本。
CookServer1.0.exe SHA256 B0CF85C17C05A105B2AAA00E0C6E8F5F614672963AC74D52B642248227D885B6
CookServerTest1.0.exe SHA256 184C3BA42D01DB0A65463F2C587C951C7CDD664716288DA905340B750036DB6E
HiRedis.dll SHA256 1F108FD4F715B2355DE2BC0FE6CE4B5A42C0BECA2C1011657A7676234D3963F7
libmysql.dll SHA256 EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
common\CookServer\symbols-CookServer-20261016-ctask-http-audio.7z SHA256 9DA2CEC632F20D30798C941177D7A4FCA3A3B1DD2D8A187E0200462FC5119C45
部署：CookServer与src/CookWx配套更新；保留服务器现有INI、CookServerRes、MySQL/Redis及网关身份。旧INI新增[Gateway] BusinessThreads=4、VoiceThreads=2、MediaThreads=2和[Voice] ControlThreads=4时可用上述默认值。HTTP仍由CookServer自动拉起/关闭，默认5208，现在同时承载/video/及/audio/；反向代理/HTTPS合法域名须同时覆盖两类路径并保留Range，其他业务和图片上传等继续网关。无需另装Node、Python或新运行DLL。
本轮未进行微信GUI/手机、公网HTTPS、听感、长时弱网及生产容量验收；Node真实HTTP/Wasm网络测试不等于手机音视频已验收。视频由官方video控制缓冲，不承诺已播内容永久离线或零重复流量。进入排程前初始必需音频仍须真正准备好，后续后台预取，不能虚报就绪。

2026-10-17 独立CookHttpServer与真实模拟器播放检查
本轮目标：单独生成与CookServer同版本的CookHttpServer，仍由父进程管理媒体与语音生命周期；验证真实网络路径并明确用户服务器的当前失败，不能用HTTP字节检查代替微信原生播放。
用例：沿用87/88地址与HTTP功能、89至93语音任务专项；本轮执行受影响C++功能及8×20短压力、既有网关身份/取消恢复、媒体并发及父进程异常退出。HTTP独立套件由11组扩为12组，增加独立媒体程序拒绝无父通道启动；检查真实进程名为CookHttpServer1.0、完整GET/HEAD/Range/ETag/安全边界、16×10随机范围、音频类型、背压和退出。官方GUI采用实际Wasm、Account、网关及原生video，观察真实timeupdate和三次seekcomplete，不伪造播放事件。
环境：独占测试目录、端口24170/24370/24670、MySQL/Redis和Account隔离副本；只读复制真实视频素材，不操作正式业务数据库。用户公网诊断仅经授权账号正常登录和只读播放/HEAD，不修改菜谱/钱包/资料；凭据不存入脚本或报告。
当前事实：公网175.24.198.162网关5203可达，原生video实际5208地址连接超时，回报MEDIA_ELEMENT_ERROR: Format error，无播放进度，记为失败而非通过。服务器本机监听和两层防火墙待外部检查。本机候选及发布HTTP、后端和官方GUI结果如下；公网失败单独保留。

最终结果：VS2013/v120 Release x64的CookServer、独立CookHttpServer及CookServerTest编译通过。CookServerTest 88项中87通过、0失败、1语音禁用未执行；8线程×20短压力160/160。真实Wasm/TCP网关、隔离Account/MySQL/Redis、32次512KiB HTTP范围读取共16MiB与账户并发、取消/恢复/会话替换通过。实际查询子PID的Windows进程名为CookHttpServer1.0，正常停止及强杀父进程均回收该子进程。
89至93受控语音任务专项5/5通过：独立HTTP进程内真正启动合成夹具，父子IPC只传元数据；普通请求不被阻塞、身份隔离、排队/运行取消、连接断代、片段/封面并发及有未释放语音时关闭均通过。该专项不等于本轮真实男女声听感验证，原声库/模型未修改。
独立HTTP候选及common发布后分别12/12：额外验证无父通道启动明确失败，原11组GET/HEAD/Range/ETag/安全隔离/16×10范围/音频/背压/退出均保留。Node完整客户端自查219/219，0失败/跳过。
官方微信开发者工具最终候选实测通过：真实Wasm/wx.TCPSocket注册登录、VIP0可见布局、账户安全页、原生HTTP视频连续播放及三次真实定位，之后“我的”保持正常身份。三次目标/实际/确认毫秒：
79.649400s / 79.649400s / 609ms
19.912350s / 19.912350s / 227ms
53.099600s / 53.099599s / 99ms
原生video实际读取本机HTTP地址，未注入play/timeupdate/seekcomplete成功事件，source在连续播放中保持不变。本轮GUI对应精确服务端与媒体程序字节已和common发布文件比较一致；不是前一版的历史GUI结果。
公网失败仍有效：用户授权xylsxyls实际登录后，当前服务器返回http://175.24.198.162:5208视频能力地址，HEAD连接约21秒后超时，native回报MEDIA_ELEMENT_ERROR: Format error、未产生播放进度；网关5203 TCP连通。外部不能仅凭超时确定服务器未监听还是哪一层防火墙/网络拦截，已请用户检查就绪日志、Windows入站规则和云安全组。不能把本机GUI通过写成用户公网、手机或正式HTTPS已经通过；无远端服务器修改权限，本轮未修改线上防火墙或配置。
批次：后端v3-smoke-1792169272130-30780；官方GUI v3-smoke-1792169373274-35780；语音并发v3-smoke-1792169510874-28456；候选HTTP video-http-1792168960964-28896；发布HTTP video-http-1792169625299-31508。初次现场自动化曾读到编译过程的旧页面，修正为等待真实登录页和实际feed后，才得到上述公网失败证据；没有把旧页或无组件状态当播放通过。事实写入本文后清理本轮报告、隔离库、截图与构建产物，测试源码保留。
发布common/CookServer包含两个不同入口、不同二进制的CookServer1.0.exe/CookHttpServer1.0.exe及CookServerTest1.0.exe；两程序版本共用src/CookServer/version.txt。PE依赖闭包、匹配PDB GUID/age、7z完整性及解压逐字节均审计通过，保留原voice-runtime及其匹配符号；libmysql原件不变，HiRedis随隔离SDK重建。不发布Account/网关产品，也没有修改其代码。
CookServer1.0.exe SHA256 D2C7D5350A3BDBB998DFA206D17D65687ADA60C531C2B57DEFBFCD0B8A5C0CE3
CookHttpServer1.0.exe SHA256 C34EEA2F8627FCA198CB1FB7CD1D35840DA5F0F8AFB20AEF17AF95C5FD375A74
CookServerTest1.0.exe SHA256 5962EC31EFFCFF76CA60F9F15F610937B78E03269B8D15DC0C0E6A2F18B61D0F
HiRedis.dll SHA256 570C67E1BC2D247480631AC7D666B38FF63D302F0B96145984E7F470FA5D2252
libmysql.dll SHA256 EF10128A947DBC3942D49C19192FC64340033F131C95A065195559128ED42ADD
common\CookServer\symbols-CookServer-20261017-separate-http.7z SHA256 07FBB6583E0FAD5664F019AF5340106E29F91ACD32A2290D80569110478FF914
部署需同时复制两个EXE及本包所需DLL，保留服务器INI、CookServerRes、MySQL/Redis及网关身份。只运行CookServer，媒体程序自动启动；没有第二份INI。当前默认HTTP 5208需对客户端可达，正式HTTPS域名尚待配置。若只替换主EXE而漏复制同版本CookHttpServer，程序明确报缺少媒体程序，不会退回同名子进程。

发布目录健康复验：使用common/CookServer/CookHttpServer1.0.exe复制至隔离目录启动，14组HTTP/租约/并发/停止全部通过（http-published.log）。未用正式INI启动CookServer，避免访问正式数据库。

2026-10-25 S3计划：HTTP断流首次重试、并发同文本只下载一份、成功缓存不重下、403不盲重试、连续失败有界；登录跳转不更新不存在的tabBar；视频共用白色信息区；菜单优先小封面；页面隐藏后旧回调不干扰当前页面；排程计算不触发媒体目录扫描且不与封面编码共队列；认证诊断RPC经IPC读取原子流量计数、不泄露路径或能力；HTTP一秒发送率、连接数、空闲断开原因；真实双进程Range/音频混合并发、取消和正常退出归档。原生结果、Node契约、官方编译及GUI分开记录。网络异常仍保留真实诊断，不以隐藏错误作为通过。

2026-10-25 S3发布完成：common/CookServer三个EXE与最终冻结候选逐项SHA一致；symbols-CookServer-20261025-playback.7z已校验5份匹配PDB并回读一致，只留最新符号。HiRedis/MysqlCpp/libmysql/FFmpeg运行DLL保持原字节，mysql.data及导入导出脚本未改；INI只改6项视频策略和新增媒体容量显示配置。最终摘要src/temp/CookPlaybackReliability-20261025/final-summary.json。客户端新日志保留绝对时间戳和本次运行ID，便于区分跨次保存的旧错误。GUI/手机未验收边界仍有效。

*/

/** CookServer黑盒测试客户端入口声明
*/
int32_t runCookServerTest(int32_t argc, char* argv[]);
