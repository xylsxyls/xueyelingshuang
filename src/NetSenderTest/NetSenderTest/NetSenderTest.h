#pragma once

#include "NetSender/NetSenderAPI.h"
#include <atomic>

/** NetSenderTest 接口测试
需要协作停止时，在本次控制台输出的批次目录创建名为 STOP 的普通文件。瞬时用例及已启动的限时子进程完成收尾后按真实结果记录。窗口压力用例每 64 轮检查停止标记，已开始后响应停止计为 cancelled；已选但未开始的项目在 summary.tsv 中记为 not_run_batch_stopped，未选的项目记为 not_selected。中止了所选用例的批次返回非零。
Windows x64 Release 验证了停止和失败报告。运行用例 17 时请求停止，17 通过，18 记为未开始；测试副本延长用例 4 的首轮，在运行中请求停止，4 计为取消，12 记为未开始。额外提交一份重复数据时，16 判为失败。将 17 的两种关闭通知分别推迟到下一轮时，两项同轮检查各自检出错误。网关顺序用例在插入入站客户端后提前失败时，宿主能正常报告原检查位置。正式测试程序不含这些故障注入。
无参数或 --all 执行全部用例；--cases 1,2 指定编号，--instant 和 --stress 按分类执行。
1 瞬时。核对一个二进制 NIP2 DATA 的固定头、代次、64 位编号和二进制正文；目标代次无效时不得生成输出。
2 瞬时。发布两个连续编号，重复确认不重复释放，越界确认和跳号接收不改变已观察数。
3 瞬时。从正式桌面提供方创建和回收静止客户端，重复创建拒绝替换、空指针回收可重试。
4 压力。循环 4096 次发送和接收，逐次核对下一编号、发送窗口余量、收件进度和重复确认。
5 瞬时。用 OPEN、ACK、END 的固定字节核对控制包；最大 DATA 先用差一个字节的缓冲查询长度，再用恰好足够的空间校验整个正文及两端哨兵。编码长度与描述符、正文或输出区重叠时应拒绝并保留原值，输出区与输入重叠时也应拒绝。解析目标与报文重叠应保留输入；相邻且互不重叠的输出和长度可正常编码。
6 瞬时。创建两个独立客户端；准备前逐一调用配置接口应拒绝，失败诊断归属当前客户端，静止轮询及关闭保持诊断和零代次。
7 瞬时。准备本进程的接收器，设置派发方式、目标 PID、连接池、请求池、提交池及压缩类型；核对非法配置后的诊断、更正重试和资源回收。让直连和服务连接分别接收错误 TLS 角色、全零设备、非法能力、请求数、块长和期限，两条路径都应返回 NI_INVALID_ARGUMENT，随机数回调次数保持为零，连接代次保持为零。更正后在同一客户端启动服务连接。
8 瞬时。在独立测试进程中实测自管接收器 2 块、每块 17000 字节，并把收件箱注册数限定为一槽。第二个客户端应背压，释放第一个后重试成功。物理块正文容量为 16988 字节时，把接收积压额度压到仅可接纳 16439 字节，用真实发送核对 16439 和 16440 的边界。首次自管准备应报告 NI_BUFFER_TOO_SMALL 并回收接收块；外部托管、透明运输和 TLS 运输均应拒绝过小的容量，外部接收器由宿主继续持有。发送通道按目标有效限额判断。自管限额改为恰好 16440 后，同一客户端重试成功。显式启用低内存配置后仍须保留宿主指定的接收块大小和积压上限；带内存策略的准备接口在外部接收器过小和注册槽已满时应分别报告对应错误。
9 瞬时。将真实 peer 池限制为一槽，TLS 与透明运输都以默认预热提示 32 启动监听；初值大于配置上限和零预热提示分别被拒绝。收件箱每次增长一个 OPEN 槽，三包入队后每轮只消费一包，再投入两包须累计增长四槽。另核对底层队列九项设置的默认值，逐项验证无效维护预算、让步和休眠参数仍保留原实例。两个同时存活的收件箱分别允许按两槽增长和拒绝增长，实际入队和自动维护均符合各自策略。直接读取两条底层队列，分别核对重试次数、休眠毫秒数、分布计数、预约取消、维护间隔和预算，确认两个实例可以采用相反的布尔设置。NetSenderLocalHubTest 验证两个路由各触发一次一槽扩容。本例还检查 IPC、TLS、十个调度字段、管理链路预算、编解码设置及第二个运输退出后的收件箱所有权。导入预算为一、退役代次输入排在合法 OPEN 前时，执行者应在第一轮得到 0 毫秒等待，下一轮准确取出该 OPEN；队列清空后恢复宿主等待上限。
10 瞬时。未连接时请求和交付票据均不能成功，独立输出清零；查询票据及网关状态后仍可读取提交诊断。
11 瞬时。检验外部接收器先声明、后启动及容量下界；销毁最后一个客户端后外部接收器仍由宿主持有。
12 瞬时。随机入口接受空操作及 8192 字节，拒绝非法范围；检查输入输出边界、指针宽度及执行者数量的边界。
13 瞬时。核对服务默认值与逐字段边界，观察直接、托管接入配置回调与失败回滚。configureDependencyCompression 接受有效类型、拒绝零类型并可清空白名单。将代理记录池限制为一槽，首个 RPC 被接纳，第二个背压，复位后可接纳。configureCancelTimeout 拒绝零值，接受 29 毫秒，接纳请求后拒绝重配。
14 瞬时。对当前测试进程的独立网关租约调用 findGateway：负值应返回 NI_INVALID_ARGUMENT，固定 PID 在租约未就绪及释放后均为 NI_NOT_FOUND，失败清空输出，就绪时返回该 PID。自动发现读取当前启动代次下服务端角色的固定协调页，校验完整 PID 与创建身份及 READY 状态；不扫描同名进程。核对管理网关默认策略、连接池、TLS 密文队列、客户端池和接收信用窗口。接受 131072 字节窗口、拒绝零窗口，压缩白名单可设置和清空；配置失败后连接沿用原上下文，独立实例分别计数。白盒直接设置网关为管理认证后的登记等待阶段及其截止时间，每次调用真实 poll 前先重置 NetExecution。把截止设为当前单调时间加 30000 毫秒，宿主查询最多 60000 毫秒的等待时，返回值须大于零且不超过 30000；嵌套两个 NetSenderExecutionScope 时，内层和外层执行者分别只观察到本作用域内的登记期限。把截止设为当前时刻后，只回调一次 NI_TIMEOUT，下一次查询恢复 60000 毫秒。
15 瞬时。桌面客户端配置回调分别抛出 std::bad_alloc 和 std::runtime_error，预期返回 NI_NO_MEMORY 和 NI_INVALID_STATE，两次输出均为空，继续使用同一变量后能创建并准备成功。另检验负值透传及非法正值处理；直连与服务工厂分别将上下文传给真实组件，服务工厂使用本测试 PID 的隔离租约。直连传入空指针、空字符串、零端口或超过 65535 的端口时应清空连接号、返回 NI_INVALID_ARGUMENT，配置回调次数保持不变。合法端口 65535 应进入配置回调。
16 瞬时。在本进程接收器上配置发送器的生产者表；打开时应用已复制的参数；核验失败重试、打开后拒绝重配及实际消息回调的 PID、类型、长度与内容。同一线程随后经同一通道发送结束标记，接收器须依次看到一条数据和该标记，才可停止；数据重复或错序均失败。
17 瞬时。通道设置零推进预算、本地运输设置压缩级别 10 均应立即返回 NI_INVALID_ARGUMENT；保持此前有效配置并继续完成真实 TLS 收发。父进程用公开测试证书监听 IPC/TLS。第一个子进程协商能力 27，依次发出 PING 1、2、3，并应答服务端 PING 7001。随后以两种方式提交 4096 字节 RPC，核对两次回应、紧凑 EVENT 及二进制 DATA_ACK。beginSendRequest、beginSendData 分别经历 NI_READY、NI_OK，再查为 NI_NOT_FOUND。连接记录池、请求池和提交前端记录池各自从零容量增长。交付结束后，再收到已消费的 PONG 1，关闭回调恰好一次，原因为 NI_PROTOCOL_ERROR（-2）。 另在真实会话就绪后提交两个请求和两张发送票据，带着尚未完成的票据退出客户端作用域。执行者与监听器应持续存活至两笔请求各收到一次取消通知、客户端销毁且本进程接收租约归还。Windows x64 已验证静态 SDK 的 Release 和 Debug，以及 NetSender DLL 的 Release，三种组合均通过本用例。
另在真实就绪的桌面 TLS 会话中，每次重置执行者后分别调用六种提交接口及首次主动关闭，等待上限 100 毫秒均应变为 0。非法参数、重复提交、重复取消、重复关闭或静止客户端关闭保留 100 毫秒；记录自定义提交门的通知次数，并核对未完成请求和票据的关闭结果。
第二个子进程复用一个 NetSenderClientChannel 连接两次，两代分别自动回复 PONG 并收到二进制回显。新代次递增，旧号发送和配置被拒，旧号 close 后新代仍能收发并正常关闭。第三代收到已知 EVENT 后在帧回调内调用 shutdown，第四代在就绪回调内调用 shutdown。触发回调的那次 poll 返回时应已交付唯一的 NI_CANCELLED 关闭通知，且 poll 返回 false；分别收到一帧和零帧。再次停止或轮询不产生通知。两个子进程各限时 15 秒，由 PlatformTest 回收；运行时可通过 PLATFORM_TEST_CMAKE 指定 CMake 的路径。
18 瞬时。核对 NetSenderLegacy 四种公开封包重载的原生整数、PID、嵌零正文、空正文和边界。在同一进程中直接调用 ProcessWork 接收回调，检查两侧全部消息分发。空指针配零长度时，客户端透明消息、服务端初始化应答和服务端透明消息各交付一次，带子头或初始化字段的类型均跳过。截断首部、无效长度、非零长度空指针、错误字段和未知类型均不得通知业务对象。另在限时子进程使用按 PID 隔离的 ProcessWork 逻辑名，核对 initClient 和 sendClientInitResponse 成功时分别只发布一条完整登记消息。单项合法但合计或编码超限时，两种调用均无登记通知。用两个独立逻辑名分别验证管理器路由。四个发送入口的字符串和缓冲区重载都须把正确的消息类型、两个本机整数及嵌零正文交给对应收件端。同步发送后检查有序标记；异步投递用同一 post 队列的标记确认完成。通过 initClientReceive 和 initServerReceive 登记的监听器须收到相应业务回调，initClient、initServer 和 sendClientInitResponse 须将登记数据送到正确的管理器。
19 瞬时。受控时钟核对直接与服务运输的固定截止、迟到回调、双实例等待隔离，拒绝越过截止后发布就绪或续用旧预算。
20 压力。真实父子进程验证prepare时配置副本、只消费一次准备结果、物理池容量边界以及TLS完整正文回显；停止后由父进程确认子进程已退出。
各项独立选择，6～11 在唯一生命周期执行者上完成。6、7、9、10、11、15 由主报告进程逐项启动客户端夹具，各自最多运行 15 秒。未正常退出的夹具记为失败，调度器继续执行其余选中项。Windows x64 Release 的临时验证副本将第 7 项延迟 20 秒，选择 7、12 两项后约 15.1 秒退出，报告分别为失败和通过，总计执行 2 项。正式用例无此延迟。7～9、11、15～17 的共享内存接收器在测试进程中创建和释放。用例 8 单独启动限时子进程，避免改写后续用例的模块池默认值。生产网关部署和跨网络重连须另有对端证据。
Windows 和 Linux 先按实际目标运行 bash src/NetSenderTest/version_release.sh <bit> <lib或dll>。x86 用 32 或 64，小端 Linux ARMv7-A hard-float 用 arm32，小端 Linux AArch64 用 arm64。Debug 对应 version_debug.sh；网关宿主只链接静态库，入口为 bash src/NetGatewayTest/version_release.sh <bit>。不带参数时，Debug 默认 32、Release 默认 64，两者都用静态库。
macOS 使用与本版源码、目标架构和配置匹配的预构建 SDK。CloudRebuild 准备第三方依赖时，Intel Mac 的平台选择器是 mac-intel64，Apple Silicon 是 mac-apple-silicon64。NetSenderTest 构建时从本版源码准备白盒头。网关联调宿主使用独立的静态测试 SDK，按其说明执行 bash src/NetGatewayTest/version_release.sh --headers-only "<静态测试SDK>"。
原生 CMake 及 SDK 发布后，NetSender 发布当前 NetSenderAPI.h 所引用的公开头，包含桌面协调和服务端角色租约接口。增量构建 NetSender 目标也会同步公开头；在 Linux x86-64 交叉构建目录删除或改写 SDK 的 NetSenderAPI.h 后重新构建，已核对恢复内容与源码一致。NetSenderTest 的 VS 和 CMake 工程在各自的构建目录准备内部头、两个受控运输用例的实现文件和当前 SDK 的 NetSenderMacro.h。
Windows 使用同位宽和运行库的目标 SDK 构建 NetSenderTest.sln。Linux、macOS 使用 cmake -S src/NetSenderTest/NetSenderTest -B <build> -DSDK_ROOT=<SDK> -DCMAKE_BUILD_TYPE=Release。
Linux ARM 在同一 CMake 命令添加 -DBIT=arm32（ARMv7 hard-float）或 -DBIT=arm64（AArch64）；使用匹配 ABI 的 SDK 和工具链，在相应设备运行构建出的程序。
构建命令为 cmake --build <build> --config Release。含子进程的用例通过 PlatformTest 调用 CMake；直接运行测试时，将 cmake 加入 PATH 或将 PLATFORM_TEST_CMAKE 设为本机 cmake 可执行文件的绝对路径。部署测试程序时将同一配置的 NetSenderIdentityFixture 放在 NetSenderTest 同级（Windows Debug 两者均带 d 后缀）；POSIX 还需同目录的 NetTestProcessSupervisor。租约夹具在系统临时目录排他建立并回收本轮目录，报告可独立放在调用者指定的位置。在本机或目标机运行 NetSenderTest --all，退出码 0 表示所选测试全部通过，1 表示测试或报告写入失败，2 表示选择无效。
功能测试默认在测试程序同级的 reports 目录下为每次运行单独建目录；可用 --output <目录> 指定已有或待创建的输出位置。控制台显示本批路径。默认批次用途为 development。前期验证传 --purpose preliminary，正式验证传 --purpose formal；两者均可与用例选择和 --output 同用。batch.tsv 记录所选用途、程序和实际加载的项目动态库的身份，case-<编号>.tsv 随每项记录开始状态、预期、实际退出码和耗时；断言失败时 detail 记录源文件、行号和判据，子进程失败时附可取得的输出。summary.tsv 记录实跑、通过、失败、未选的编号或数量。中断时已落盘的用例可单独读取。
网关联调用例有独立入口。Windows 在仓库根目录执行 MSBuild.exe src/NetGatewayTest/NetGatewayTest/NetGatewayTestModules.vcxproj /p:TestModule=sender /p:Configuration=Release /p:Platform=x64 /p:TestSdk=<完整静态SDK绝对路径>。运行 <SDK>/lib/NetGatewayTest-sender.exe <专用测试节点的identity.dat绝对路径>，成功输出 NetGatewayTest-sender PASS。该身份只用于测试，须能通过网关节点证书验证；宿主从同一文件为父子进程加载身份。身份所在目录可只读。子进程日志写入系统临时目录，成功后自动删除。Windows x64 Release 实测父子进程均能读取含中文和 emoji 的身份路径，日志只在另一临时目录创建并删除。
Linux 和 macOS 的网关宿主使用 src/NetGatewayTest/NetGatewayTest 下的 CMake 工程，传入 -DSDK_ROOT=<完整静态SDK>、-DDEBUGRELEASE=release、-DLIBRARIESRELY=<以分号分隔的目标静态库文件名列表> 和 -DNET_SENDER_TEST_IDENTITY=<专用测试身份绝对路径>。在命令行引用整个库列表参数，保留分号。CMake 的 -DBIT 为 Linux x86 的 32 或 64、Linux ARM 的 arm32 或 arm64、Intel Mac 的 64、Apple Silicon 的 arm64。macOS 分架构使用对应 SDK 和构建目录。构建 --target NetGatewayTest-sender 后，在构建目录运行 ctest -R '^Module-sender$' --output-on-failure。身份路径留空时禁用该可选项。显式路径传到测试机，由宿主在运行时打开和验证；路径无效时测试失败。
--benchmark 单独度量预分配缓冲下 1024 字节正文的 NIP2 编码。每次编码检查返回码和长度并取一个正文字节参与校验。
PlatformTest 预热后倍增批量，选择连续两次达到约 20 ms 的批量或达到迭代上限。九批分别计算每次编码的纳秒数，输出 iterations、samples_ns、median_ns、q1_ns、q3_ns、checksum。
对比时记录 CPU、亲和性、电源模式、编译器及配置；固定宿主后预热一个进程，再独立运行五次，汇总各进程的中位数和范围。配置入口及错误路径按契约断言，无单项计时。IPC 端到端吞吐、排队和交付延迟尚无此基准数据。
当前 NIP2 编码包含输入和输出区间校验。Windows、桌面 Linux（含 ARM）及 macOS 均缺少当前实现的性能测试数据。
当前版本功能实测（2026-12-05）。Windows x64 Debug、Release 静态 SDK 各运行 20 项，均为 20/20 通过。Windows x64 Release 使用 NetSender.dll 和静态下层依赖，另行逐项运行 20/20 通过。主程序的 PE 导入表包含 NetSender.dll，隔离租约子程序编入同版 NetSender 实现。Win32、Debug 动态链接和所有依赖均为 DLL 的配置尚未实测。本次未运行 --benchmark。
Windows x64 Release 的当前网关宿主覆盖 NetSenderServiceWhiteBoxCases 回归。NetGatewayTest 107（NetSenderServiceQueueTest::run）在预算为 1 时，健康来源第二轮收到消息，受阻来源恢复后按 0、1 顺序交付。145（NetSenderServiceOutgoingTest::run）收到线上 CLOSE 原因 fffffff7，关闭回调得到 NI_TIMEOUT（-9）。两项均通过。出站用例另给外层 CLOSE 原因 0 和 -9，分别配合有、无认证 TLS close_notify。已接纳业务前缀都先于唯一关闭回调交付；外层 0 分别得到 NI_OK、NI_TRUNCATED，显式 -9 两种情况下均保留。原始隧道 CLOSE 携带正值 1 时报告 NI_PROTOCOL_ERROR。
同一平台上，NetGatewayTest 239 的 NetGatewayReceiveTest::run 调用 NetSenderManagedAccountCase::run。该依赖握手回归单项通过，双方协商能力 31，成功转发事件 701；迟到的匹配 PONG 释放编号 1，下一次 PING 使用 2，直至空闲期限仍无应答时收到 NI_TIMEOUT（-9）。另以独立 TLS 连接成功转发一条合法 EVENT，再将 Account 最后接收时间设在空闲期限之前，向该连接的真实监听器再次交付同一帧。实测以 NI_TIMEOUT 关闭，原业务队列仍只有一条。
服务网关以两个独立入站客户端检查握手期限。前一个客户端的回调返回后，后一个客户端的应用握手或 TLS 握手若已过期，都不能收到就绪通知，分别报告 NI_TIMEOUT 或 NET_INTERFACE_TLS_TIMEOUT。应答入队时跨过截止也不能使应用握手就绪。及时的应答须由真实对端成功解密并完成协商。 同一客户端首帧回调耗时跨过空闲截止时，第二个业务帧应被拒绝；已接纳并进入排空的有序前缀仍完整交付。
NetGatewayTest --sender-link-audit <测试身份文件> 调用 NetLinkTestCases::senderDrainAudit。两个独立 IPC 进程完成管理 TLS 认证，接收进程先记录 NTW3 到达顺序，再用公开 poll 分派。Windows x64 Release 的五个场景中，先到 BYTES 后到 CHANNEL_CLOSE、先到 CREDIT 后到 BYTES、业务监听连续拒收至少两次后恢复，以及发送方不预先排空即连续提交 BYTES 和 CHANNEL_CLOSE 或 CREDIT 和 BYTES，线上顺序与回调顺序均一致，每条仅交付一次。
NetLinkTestCases::senderDrainAudit 使用两端真实 TLS 连接和固定的单调时刻，核对等待 PONG 和无输入的 10 毫秒期限。Windows x64 Release 实测，9 毫秒时匹配 PONG 和完整 EVENT 均正常接纳，10 和 11 毫秒时均仅关闭所属连接一次，原因为 NI_TIMEOUT。已经失去反向运输和已经收到有序 END 的两个场景均交付了此前的完整 EVENT。
同一平台的 NetLinkTestCases::senderDrainAudit 检验了管理通道在原始运输 ready 前收到两次关闭并两次收集，最终槽位占用回到初始值、只回调一次 NI_TIMEOUT，且无就绪或数据回调；六种已经 ready 的排空场景也通过。该入口还在管理通道 0x8102030405060708 上收到小端信用字段 34 12 00 00，实际可发送额度回升 4660 字节。随后由服务端发起关闭，在认证 TLS 对端核对通道字段为 08 07 06 05 04 03 02 81、关闭原因为 f7 ff ff ff。网关管理消息的两个字段均逐字节匹配。另将控制链路的解码步数设为 1：同一密文块中的心跳及管理帧先于后到的 BYTES，回调顺序为管理、业务。只有心跳时业务记录正常交付。另将业务管理帧排在同批匹配 PONG 之前，立即接纳管理帧时 PONG 生效；应答期限为 300 毫秒、管理回调占用至少 350 毫秒时，只交付一次控制帧并报告 NI_TIMEOUT。把 TLS 头拆成两段，在前三个字节和剩余密文之间送入 BYTES，回调顺序为业务、管理。三项均已在 Windows x64 Release 实测通过。
入站服务网关把接收窗口配置为 65536 字节。等值 OPEN 建立通道，超限 OPEN 在分配前拒绝。真实 TLS 同批送入两帧密文后收到 CLOSE，在一帧/轮的配置下两帧均先于唯一关闭回调依序交付。重复 CLOSE 保留首次原因，外层正常结束时内层认证关闭报告 NI_OK，半帧报告 NI_TRUNCATED，持续拒收至截止报告 NI_TIMEOUT。无输入期限已到时，迟到的密文和缓冲帧均未激活连接。管理链路结束也先交付两帧再通知关闭；宿主显式 shutdown 可主动终止。每轮仅交付一帧且两轮间隔超过背压期限时，两帧均收到。首次拒收后在截止前一毫秒恢复，仍可收到两帧；空输入 EOF 收到 NI_TRUNCATED。上述场景已在 Windows x64 Release 通过。
在同一 Windows x64 Release 网关宿主上，用真实 ProcessWork 投递两包。部分或完整累计 ACK 在 9 毫秒时释放相应窗口，在 10 或 11 毫秒时均保留原窗口并仅关闭一次，原因为 NI_TIMEOUT。重复 ACK 不续期，完整确认取消旧期限。迟到 ACK 与 END 先后抵达的两种顺序和反向运输失效的场景，均先交付完整记录。管理通道用真实 TLS 连续交付 A、B，A 在拒收后恢复，B 首次拒收获得新期限，最终各成功交付一次。直连服务在登记期限内收到有效应答后取得端点 19，到期收到应答返回 NI_TIMEOUT，期限内收到格式错误的应答返回 NI_PROTOCOL_ERROR。托管网关另分别交付成功应答、远端负数拒绝、非法正值和空正文应答。期限内分别就绪、保留负数、两种无效应答报告 NI_PROTOCOL_ERROR。另验证含业务字段而缺少登记状态码的应答，期限内报告 NI_PROTOCOL_ERROR，不产生就绪通知；到期后与另外四类应答一样只关闭一次，原因为 NI_TIMEOUT。上述回归均通过。
单槽关闭回归在同一测试进程内运行两个本机运输端，真实 ProcessWork 接收器持续存活，测试显式归还唯一物理槽。先前已经发布的数据必须先于 END 交付，重复 close 保留首因且只回调一次。首个 OPEN 已发布时，匹配的首个 ACK 或 DATA 可补齐结束包的远端代次；未发布 OPEN、持续无应答、接收器停止、到期、对端已结束及回调内 shutdown 均须有界收敛，错误 PID 或代次不得恢复业务。Windows x64 Release 已实际通过。上文五个父子进程场景另行验证跨进程顺序。
Windows x64 Release 用例 8 另以独立进程实测：物理上限 16988、实际接纳上限 16439 时，自管准备、外管准备、透明监听和 TLS 监听均返回 NI_BUFFER_TOO_SMALL。有效上限改到 16440 后准备成功。ProcessWorkTest 用例 88、95、111 通过，涵盖跨进程读取目标的有效上限、失效代次及有限批次池。
背压回归在原始运输、认证链路的控制帧和业务记录、托管服务的三条投递路径上先制造一次真实拒收。期限前恢复接收时应按序交付；从首次拒收起达到期限后，即使接收方恢复也须走超时终态，且不得额外交付。入站网关另让监听器首次拒收前发生延迟，再以相同的轮询起始时刻重试。应从实际拒收时刻足额计时，真实期限到达后应只尝试一次、交付零帧，且仅回调一次 NI_TIMEOUT。用例 14 通过同目录的 NetSenderIdentityFixture 子程序验证发布前、就绪后和释放后的服务发现，并验证网关生成证书请求后同步连接失败时私钥已擦除。子程序把当前服务及租约源码编入同一进程，在批次报告目录内创建并回收本轮独占租约目录。主测试仍链接准备好的 SDK。网关宿主验证出站身份副本清理、监听身份在后续连接仍可用，以及关闭期间重入后的回收。
有限记录池的分组撤销用例分别覆盖通用服务与产品服务：先填入一条无关记录，首次撤销预期返回 NI_LIMIT_EXCEEDED，原队列、文件流和服务端点均保留。释放容量后重试，两端各收到一次文件取消，通用服务还在同一通道追加广播。再次撤销不重复取消。
托管队列将预算设为一条。仍有健康来源时 remainingWaitMs(60000) 应为 0；只剩拒收项时应大于 0 且不超过 10000 毫秒，清空后应恢复到 60000 毫秒。认证链路在下层接纳、上层同步初始化失败时应返回 NI_INVALID_ARGUMENT 并清零句柄；shutdown 和 poll 后监听器仍应收到零次通知。单槽 IPC 分别覆盖透明传输和 TLS 的 OPEN、DATA、ACK。槽满时 remainingWaitMs(100) 应为 1；归还槽位后只发布一个编号为 1 的对应信封，正文完整，成功后才推进窗口或清除待发 ACK。
用例 13 在空闲代理完成 poll 后提交首项，预期等待立即归零；一槽已满时再提交，原等待上限保留。网关宿主还验证新应答及已派发子请求的首次取消须立即推进，重复取消保留旧期限并允许休眠。托管服务通过 sendEvent 成功接纳整批撤销通知后，等待应归零。入站服务网关第一次关闭已存在的通道后，下一轮须立即推进；重复关闭或关闭不存在的通道时，允许休眠，先前登记的关闭原因保留。
在真实 IPC 对端检查本机运输的公开接口。透明和 TLS 的首次出站建连、透明首条记录成功入队、可立即回收的显式关闭，都应使同轮等待归零。另测关闭回调内关闭已略过的通道，两通道各回调一次；已发布 OPEN 而对端暂停读取时，首次及重复 close 均保留 2500 毫秒的 END 重试等待。
透明运输的预算用例分别限制每轮步数或输出字节数。预算已满而仍有完整记录、下一块输入、待处理的有序 END 或可发送的尾片时，预期 remainingWaitMs 返回 0；真的只剩半包、监听器拒收、IPC 槽满或最后发送编号尚待 ACK 时，允许正值等待。将窗口预置为距末号一包，实际发布 UINT64_MAX 并交付最后 ACK 后，应以 NI_LIMIT_EXCEEDED 关闭一次并释放剩余记录。检查每条完整记录按序且只交付一次，END 在完整记录之后交付关闭。
本机自管 TLS 在同轮回调跨过 PONG 或空闲期限时，迟到帧不再交付，预期唯一关闭原因为 NI_TIMEOUT。到期前已经交付的首帧保持一次，已进入有序排空的两帧仍依次交付。在耗时回调中首次发出关闭并遇到单槽 IPC 背压，随后释放槽，预期在本次关闭的宽限内实际发布一次 END。另以有、无旧在途片的两个场景，让回调跨过 ACK 截止，分别核对首次成功发布取得完整确认宽限，以及旧确认期限到达时关闭原因仍为 NI_TIMEOUT。
当前 Windows x64 网关宿主的 --sender-link-audit 在 Release、Debug 分别通过 198、199 项内部检查。关闭观察器在动作前登记实际通道身份，覆盖 2 及 0x8102030405060708，逐身份核对唯一关闭；身份不等于客户端总数。这些是场景内部检查数，不与独立测试编号相加。当前 Linux x86_64 的网关宿主、NetGatewayTest-sender 及独立 NetSenderTest 均已交叉编译和链接。Linux、Linux ARM 和 macOS 均没有本轮运行结果。
用例 17 在 Windows x64 Release 上验证了本机 TLS 监听私钥的回收。注入初始化失败后，经公开接口检查旧收件箱拒绝重新配置，原运输再次监听仍返回 NI_NO_MEMORY；随后通过新收件箱和新运输完成配置、监听及停止。白盒分支解除原收件箱的故障注入，检查原运输改用较短 PEM 后只保留新私钥，停止时清空副本。另一独立监听器仍完成后续真实握手。最后一条连接的关闭回调内再次停止后，外层轮询擦除原监听器的副本。
Windows x64 Release 当前网关宿主还在每轮 pump 或 poll 前重置 NetExecution，并以 60000 毫秒为查询上限。已握手的 Account 依赖等待下次 PING 不超过 1000 毫秒，收到业务和发出未获应答的 PING 分别剩 500 毫秒时均受各自期限约束；无匹配 PONG 到期后先立即收尾，再按配置等待 250 毫秒重连。真实 TLS 入站连接空闲 500 毫秒时须有相应等待上界，期限到达仍按 NI_TIMEOUT 收尾。代理的 32 个等待子请求中，仅缩短其中一项到 2500 毫秒，poll 就应返回该上界，清空记录后查询恢复 60000 毫秒。三个场景均通过。
出站运输 connect 的非法地址保留 60000 毫秒等待，成功后使等待归零；推进就绪后实际提交 OPEN，再调用 shutdown，应立即安排发送逻辑 CLOSE。重复 shutdown 时无新增工作。
同一网关宿主让已认证的管理对端暂停读取，保留透明输出池该尺寸级的八个槽，随后接纳一条 16000 字节记录。出站和入站各有一条 CLOSE 遇到真实发送背压。最长等待配置 1000 毫秒，两条路径实际返回的剩余等待均大于零且不超过 1000 毫秒。截止前归还槽位时，出站通知应提交并清除计时。入站在截止时收尾；已到期的出站通知也应保留持续背压的 NI_LIMIT_EXCEEDED，只交付一次服务关闭回调。
直连登记等待用例在两个真实 IPC/TLS 进程间执行。子进程接收 HELLO 后保持连接且不回复。登记期限为 200 毫秒，每轮 poll 前重置 NetExecution，待本轮无立即工作时读取宿主等待值。首次观测的正等待应不超过 200 毫秒；随后把待处理的登记截止设为当前单调时刻，只应报告一次 NI_TIMEOUT，且不应收到就绪或业务回调。判定只比较 200 毫秒的等待上界，不以操作系统实际唤醒时间作判据；等待值不作为接口性能数据。
Windows x64 Release 的 NetGatewayTest-sender 在两个真实 IPC/TLS 进程间验证直连服务停止。登记后分别在 poll 之外、onServiceReady 内和 onServiceFrame 内调用 shutdown，三种情形预期均收到一次 NI_CANCELLED。回调内停止须先结束当前回调再交付关闭通知。关闭回调内再次停止并抛出测试异常，后续重复停止及析构均不得再次通知。无效 PID 同步连接失败应无通知。四种情形的期望关闭次数依次为 1、1、1、0；就绪时可发送，停止后端点为零，send 返回 NI_INVALID_STATE，poll 返回 false。
Windows Debug 的网关入站用例在登记应答解析的首次普通分配时延迟 200 毫秒，登记剩余 100 毫秒。正常应答、业务拒绝以及缺少状态码的应答均应只回报一次 NI_TIMEOUT，不得发布服务就绪。该延迟用于验证时序，不计为接口性能数据。

*/

/** 当前尾部截断和池回收回归
NetGatewayTest 的 --sender-link-audit 复用本工程的 NetSenderInboundGatewayCase 和
NetSenderTlsDeadlineCase，在 Windows x64 Release/Debug 均通过三个尾部截断场景：
两条完整业务帧后追加缺最后一个字节的真实 TLS record，前两条各交付一次，终态唯一 NI_TRUNCATED；
完整 NTW3 记录后分别追加 24 字节头的前 23 字节、三字节正文的前两字节，完整前缀各交付一次，
不完整后缀不交付，终态唯一 NI_TRUNCATED。重复 END/收集不产生第二次通知，
通道对象池和相关正文池 occupied 回到零。既有 HalfFrame、Partial 和所有其他场景保留。
内层使用真实 TLS；外层使用真实 NTW3/NIP2 入口与受控运输，不能替代跨进程端到端测试。
*/

/** Windows x64 Release 静态 SDK 的本机 TLS 自管心跳回归
NetGatewayTest-sender 对定时 PING 和应答 PONG 分别检查单槽恢复、持续背压超时、背压期间重复停止和正文池错误。
262144 字节的事件占用唯一控制记录槽，真实 TLS 对端在容量归还后先收到完整事件，再收到唯一心跳帧。
共八个场景通过，超时、停止和池错误分别交付一次 NI_TIMEOUT、NI_CANCELLED、NI_INVALID_STATE。
*/

// 连续窗口用例实际发布和确认的总轮数。
const unsigned kSenderWindowRounds = 4096;

// 调度器以显式稳定编号选择场景。
enum NetSenderTestCaseId
{
    // 56字节数据头和借用正文。
    kSenderPackets = 1,
    // 累计确认和接收顺序。
    kSenderWindow = 2,
    // 静止客户端的生命周期。
    kSenderClient = 3,
    // 多轮次的窗口推进。
    kSenderRepeated = 4,
    // 控制包布局和单包容量。
    kSenderPacketLimits = 5,
    // 创建到准备之间的状态约束。
    kSenderUnprepared = 6,
    // 静止客户端的公开配置。
    kSenderConfiguration = 7,
    // 共享接收器槽数和重试。
    kSenderReceiverPool = 8,
    // 本地及链路组件的实际配置入口。
    kSenderLocalPools = 9,
    // 请求和交付输出参数。
    kSenderTickets = 10,
    // 外部接收器的声明和归还。
    kSenderExternalReceiver = 11,
    // 无客户端的公共入口边界。
    kSenderUtilities = 12,
    // 服务端配置。
    kSenderServiceConfiguration = 13,
    // 网关端配置。
    kSenderGatewayConfiguration = 14,
    // 桌面客户端及两种运输的配置回调归属。
    kSenderDesktopCallbacks = 15,
    // 向自己的接收器提交短消息，检查生产者参数和内存交付。
    kSenderIpcProducer = 16,
    // 父子进程在 IPC 上进行 TLS 协商及 RPC、EVENT 交付。
    kSenderTlsNegotiation = 17,
    // 旧兼容接口封包和两个借用接收观察者。
    kSenderLegacyCompatibility = 18,
    // 受控时钟核对等待边界、迟到回调及双实例隔离。
    kSenderWaitingBoundaries = 19,
    // 真实进程验证准备时的配置副本、单次消费、物理池容量及TLS回显。
    kSenderPreparedLocal = 20
};

// 选择器、名称、预期与实现使用同一份只读登记。
struct SenderTestCase
{
    // 供 --cases 使用并写入报告的固定编号。
    unsigned id;
    // true 归入 --stress，false 归入 --instant。
    bool stress;
    // 控制台显示的场景名称。
    const char* name;
    // 运行前显示的可观察预期。
    const char* expected;
    // 无参数用例入口，返回 0 代表通过。
    int (*run)();
    // 随本项执行的内置素材、配置及操作。
    const char* input;
    // 需要由父进程限定客户端生命周期及异常收尾的总时长
    bool isolatedClient;
};

// 独占测试客户端及两种发送票据，在监听器和执行者仍存活时完成收尾
struct SenderTestClient
{
public:
    // 本用例独占；成功释放后由生产 API 写回空。
    NetSenderClient* m_client;
    // 当前用例的请求发送票据，零表示尚未取得
    uint64_t m_requestTicket;
    // 当前用例的数据发送票据，零表示尚未取得
    uint64_t m_dataTicket;

public:
    /** 从空句柄开始，由用例检查 createClient 的返回值
    */
    SenderTestClient();

    /** 关闭仍活动的客户端，逐轮结算已取得的发送票据，并归还接收租约
    */
    ~SenderTestClient();

private:
    /** 独占句柄只能被一个用例释放
    @param [in] other 不可复制实例
    */
    SenderTestClient(const SenderTestClient& other);

    /** 禁止用另一个对象覆盖当前负责释放的句柄
    @param [in] other 不可赋值实例
    @return 不可调用
    */
    SenderTestClient& operator=(const SenderTestClient& other);
};

// 离线监听期间记录所有业务事件，无对端时应始终为零。
class SenderTestRawListener : public NetSenderLocalRawListener, public NetTransportListener, public NetLinkTransportListener
{
public:
    /** 创建尚未收到事件的监听者
    */
    SenderTestRawListener();

    /** 收到可投递的本机通道，peer、pid 均由本轮回调提供
    @param [in] peer 当前运输连接代次
    @param [in] pid 当前连接声明的本机进程号
    */
    virtual void onRawLocalReady(uint64_t peer, int32_t pid);

    /** 接纳本次记录，peer 标识通道，record 只在回调期间有效
    @param [in] peer 当前运输连接代次
    @param [in] record 透明记录，仅借用至回调返回
    @return true 表示消费输入；检查失败另存观察状态
    */
    virtual bool onRawLocalRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 记录指定 peer 和 reason 的关闭事件
    @param [in] peer 当前运输连接代次
    @param [in] reason 当前连接关闭原因
    */
    virtual void onRawLocalClosed(uint64_t peer, int32_t reason);

    /** 记录直接 TLS 通道的就绪通知
    @param [in] peer 当前运输连接代次
    */
    virtual void onReady(uint64_t peer);

    /** 记录直接 TLS 通道的交付通知
    @param [in] peer 当前运输连接代次
    @param [in] frame 完整业务帧，仅借用至回调返回
    @return true 表示消费输入；检查失败另存观察状态
    */
    virtual bool onFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录直接 TLS 通道的关闭通知
    @param [in] peer 当前运输连接代次
    @param [in] reason 当前连接关闭原因
    @param [in] detail 底层诊断码
    */
    virtual void onClosed(uint64_t peer, int32_t reason, int32_t detail);

    /** 记录管理身份就绪通知
    @param [in] peer 当前运输连接代次
    @param [in] identity 已认证管理身份，仅借用至回调返回
    */
    virtual void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity);

    /** 接纳本轮借用的管理帧
    @param [in] peer 当前运输连接代次
    @param [in] frame 完整业务帧，仅借用至回调返回
    @return true 表示消费输入；检查失败另存观察状态
    */
    virtual bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 接纳本轮借用的运输记录
    @param [in] peer 当前运输连接代次
    @param [in] record 透明记录，仅借用至回调返回
    @return true 表示消费输入；检查失败另存观察状态
    */
    virtual bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 记录管理通道关闭通知
    @param [in] peer 当前运输连接代次
    @param [in] reason 当前连接关闭原因
    */
    virtual void onLinkClosed(uint64_t peer, int32_t reason);

public:
    // 活跃期间收到的回调总数。
    unsigned m_events;
};

// ProcessWork 接收线程核对数据及其有序结束标记，主线程读取进度。
class SenderTestReceipt : public ProcessReceiveCallback
{
public:
    /** 初始尚无成功或失败的交付
    */
    SenderTestReceipt();

    /** 按顺序核对本用例的数据、结束标记和发送进程，重复、错序均失败
    @param [in] sendPid 此次 IPC 消息的发送进程号
    @param [in] buffer 接收正文，仅借用至回调返回
    @param [in] length 接收正文长度，单位字节
    @param [in] type 消息类型或业务类型
    */
    virtual void receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type);
public:
    // 0 等待数据，1 已收到数据，2 已收到结束标记，-1 代表交付错误。
    std::atomic<int> m_status;
};

/** 以受控时钟编译执行当前Direct和Service运输代码，验证固定截止及等待隔离
@return 全部边界通过时0，否则抛出普通测试异常
*/
int SenderWaitingBoundaries();