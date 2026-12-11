#pragma once

/*
SplitViewerServerTest 1.1 测试说明
在服务端测试工程的本地构建目录执行 SplitViewerServerTest1.1.exe。
无参数、--instant 和 --all 均运行 11 项瞬时测试。用 --cases=1,6,11 指定编号。
每项输出 PASS 或 FAIL，最后输出 total 与 failures。退出码 0 表示全部通过，1 表示断言失败，
2 表示参数或编号无效。直接用例覆盖服务任务的分类、所有权与调度，在本进程内执行。

编号与预期（SplitViewerServerTestCases::run）
 1  合法查询持有独立的载荷副本，任务完成后分类为转发。
 2  未知账号操作被拒绝。
 3  带非零父请求号的外部查询被拒绝。
 4  其他产品的请求被忽略。
 5  执行前取消的任务完成并忽略该请求。
 6  阻塞一个执行线程后，调度器选中空闲线程，在时限内完成另一条查询。
 7  接收阶段标记为超限的请求在处理时被拒绝。
 8  合法的空载荷取消帧被转发。
 9  校验账号操作号的允许范围，拒绝会话撤销事件及越界编号。
10  请求号相同时，更换来源端点、设备或代次均不再匹配原请求。
11  验证小于 8 GiB 的自动阈值、物理内存未知、显式小内存模式、共享内存块上限和完整网关帧预算。

传输联测由 SplitViewerTest1.1.exe --verify-gateway 驱动，详细环境见 SplitViewerTest.h。
驱动以 --transport-fixture --gateway-pid=<PID> --stop-file=<路径> 启动本程序，
在隔离网关中充当内部字节回显端点。真实账号和数据库联测使用独立的 AccountServer。

历次服务端验证记录。下列 common 路径及符号文件名按当时批次保留。
2026-12-08 Windows x64 Release：11/11。生产服务以 --low-memory 接入本机 NetServerManager，产品 102 经内部回显服务往返 96 次，每批 8 个在途，请求正文覆盖 0、1、8192 字节并逐字节比对。独立测试构建模拟物理总量 2 GiB、可用 224 MiB 时自动选择 16 块并登记；可用 190 MiB 时按余量保护拒绝启动；总量高于阈值时使用 64 块。在同一开发机登记后的一次空闲采样中，旧版与新版小内存模式的私有提交量分别为 12.07、10.48 MiB。此次不涉及真实账户数据库或生产服务器压测。
2026-12-07 发布核验：从空 lib 运行 version_release.sh x64，再用 VS2013 编译两个程序。已核对 PE 架构、符号身份及归档完整性，在 common 中运行 --help 和服务端测试 10/10 通过。

以下为以往版本记录。
验证：Server10/10、真实账户233/241、运输237—240（含实际102重启）以及实际common健康链路通过；详细输入、延迟、资源、版本身份与未测范围见common/SplitViewer/测试文档.txt第十一节。不是正式远端部署或数据库HA验证，用户正式数据库和已有网关进程未改。
本轮源码修复：服务端CMake Release采用-O2 -g；Windows协议和既有CTask代理业务不改。两EXE重新构建发布，实际common的ServerTest10/10通过。发布前候选的账户233/241和运输237—240（含102重启）通过；本次common主GUI健康检查为离线启动，不混作正式远端部署或数据库HA验证。
匹配符号：symbols-SplitViewerServer-20261026-gateway-current.tar.xz，两EXE的PDB已与实际common PE逐一核对GUID/Age，LZMA2极限压缩并完整读回。本目录仅保留这一份最新完整符号包，旧包已删除，临时备份按结束指令一并清理。客户端/App/Test/安装包位于相邻common/SplitViewer，不夹带其他产品EXE、账号服务或客户端网关。
原始报告、截图、日志、dump及临时回退备份按本次结束指令清理；本节保留实际结论及适用范围，不再提供临时路径入口。

网关4.29后续核对：公开Service/ServiceProxy接口未变，本业务对接源码不需要改；最新静态服务EXE由网关维护方重链并发布，SHA已与其性能修复发布清单核对一致。使用此正式EXE的字节副本执行本产品237—240运输专项通过；本次没有再次替换服务或符号。具体依赖及测试现状见common/SplitViewer/开发文档.txt第十五节及测试文档.txt第十二节。

2026-10-26工作流结束归位
结束对象：新版网关与Wasm接入及其后续账户接入、代码审查修复、网关4.29核对；不回滚源码，不新增构建或测试。
当前正式入口：common/SplitViewer的App、Test、Core及二次开发依赖；common/SplitViewerServer的服务及ServerTest。两个目录分别仅保留symbols-SplitViewer-20261026-gateway-current.tar.xz、symbols-SplitViewerServer-20261026-gateway-current.tar.xz。
当前安装包：SplitViewer-1.0-Windows-x64-Setup.exe，17632731字节，SHA256=632c3368fecc27132bc9d24e4eefca9e310fad241dac74610acca7518ead19ce；Qt官方运行组件仅进入安装包，不散放common。前文各历史模块、符号及安装包身份仅对应当时批次，不作为当前恢复入口。
本轮必要结果已归入正式文档。删除所属工作流目录、六组独占临时根（源码快照、构建、SDK镜像、试运行、报告、自产素材、诊断及回退副本）和已核实的common测试/健康检查日志。保留正式源码、可复用测试、产品资源、正式文档、当前发布程序及匹配符号；用户素材、用户运行日志和其他会话产物不在清理范围。
Windows Release x64已验证；非Windows、Wasm、真实支付、所有GPU离屏抓屏及故障全矩阵不在本轮已通过声明内。最新网关组合只执行六项增量验证，未重跑真实AccountServer/数据库。
结束清理状态：已核验所属临时目录及本轮诊断日志均不存在，用户日志和正式成果保留；本工作流已结束。
*/
