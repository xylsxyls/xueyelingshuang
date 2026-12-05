#pragma once
#include "NetWork/NetWorkAPI.h"
#include <atomic>
#include <deque>
#include <memory>
#include <stdint.h>
#include <string>
#ifndef __EMSCRIPTEN__
#include <thread>
#endif
#include <vector>

/** NetWorkTest 当前接口测试

运行 NetWorkTest --all（或无参数）执行全部用例；--cases 1,4,6-9 选择编号，--instant 或 --stress 选择类别。
正式功能批次在配置好的 CMake 构建目录运行 ctest -T Test --no-compress-output -L functional。CTest 从 NetWorkTestCases.inc 读取和程序共用的编号、名称、类型和用例信息，逐项调用同一程序，并将每项的中文名称、类型、实参、耗时、退出状态和输出写入 Testing/<批次>/Test.xml。Testing/TAG 第一行是批次目录名，报告可离线读取。原生 Windows CTest 在启动每个测试进程时将本次构建使用的 SDK/lib 放到 PATH 首位，便于找到同位宽、同配置的 DLL。直接运行 EXE 时逐项结果写到标准输出。
默认和 --all 先运行瞬时用例，再运行压力用例，每组按编号升序。--cases 将选定编号去重后按升序在同一进程执行。CTest 的 functional 批次即使并行运行也须等选中的瞬时用例全部结束，再启动压力用例；按编号单独选择时只执行该项。各用例建立自己的测试资源，故障注入和可替换的进程设置在退出时恢复。字节宿主和原生文件工厂按接口约定在进程内只登记一次。生命周期调用均由一个 owner 发起。主机和通道替身仅验证本库边界。

1　瞬时　客户端生命周期。未准备时读出代次0且未就绪；重复 create 保留原对象，默认 prepare 可重复。
已创建但尚未 prepare 的 C++ 门面调用 beginRequest、postRequest、sendRequest、postData、sendData、cancelRequest 时，直接返回值和 lastGatewayError 均须为 NI_INVALID_STATE，beginRequest 清零编号。准备后未握手的 begin 也返回 NI_INVALID_STATE 且编号归零。uninitGateway 请求关闭后 poll 报静止，destroy 置空，再次释放也成功。

2　瞬时　独立配置。准备两个不同客户端，非法压缩指针、含0类型必须被拒绝；随后为两个客户端设置不同白名单和派发策略，均可成功。
原生平台将两份配置都写入后，同时建立两条独立连接。实际通道应分别收到白名单类型11、13及控制帧预算9、15，并由不同工作线程推进。前端请求槽分别限制为1、2：到达各自上限后再预约，须返回 NI_LIMIT_EXCEEDED 并将编号归零，两个客户端随后应分别关闭并销毁。
超过4096字节的种子和缓存路径分别返回 NI_INVALID_ARGUMENT；有效种子和空配置均可使用。提交队列批量为0时拒绝，为1时接受，另一客户端仍可使用默认配置。
连接池控制帧预算为0时拒绝，为9时接受；请求池上限-2被拒绝，-1可用。

3　压力　静止观察。拒绝线程数0及 UINT32_MAX，接受2。核对指针位宽、文件后端登记。在原生平台两个线程分别读取同一句柄2000次，
每次均应得到同一静止代次0及 ready=false。两个线程退出后释放。源码同时保留既有 Wasm 能力用例。

4　瞬时　发布前配置。逐一破坏 direct、service、discovery 预算，低层创建拒绝且不发布句柄。
同步回调在实际 session、dispatch、submission 上应用配置，检查递归 prepare/destroy 拒绝。
回调负值原样上报，正值转 NI_INVALID_STATE，纠正后仅发布一次；不能带新配置重复 prepare。

5　瞬时　纯 C 和 C++ 门面。纯 C 和 C++ 翻译单元分别使用发布的 NetSender/NetSenderAPI.h。C 程序创建回调表及句柄，读取代次 0、就绪值 0。请求和 DATA 票据与正文或帧字段重叠时保留输入，独立票据在未就绪时归零；未创建的票据返回 NI_NOT_FOUND。派发接受 0 和 1，拒绝 -1 和 2，最后销毁客户端。C++ 门面另检查两类票据错误与 lastGatewayError 一致。纯 C 另通过宿主入口核对指针位宽、空表、无效随机输出、原生文件能力与非法工作者数量，并验证静止句柄的压缩、网关配置、非法服务号/PID、请求输出清零、普通 send/post 拒绝、未知请求取消和关闭后静止的状态码。

6　压力　执行者配置隔离。并行线程最大任务数0，串行线程采用另一份配置；设置后修改原线程配置对象。
合法 v1 结构到达并行线程时仍按已复制配置拒绝，串行通道则到达协议参数检查。只有一个保留槽且禁止增长的命令队列返回 NI_LIMIT_EXCEEDED。拒绝连接后允许重新选择执行者并恢复默认配置。

7　压力　原生文件。使用独立线程预算及单字节摘要块。配置零任务额度成功后，把调用方持有的原配置改为 -1。首次启动仍须返回 NI_LIMIT_EXCEEDED。显式重新配置后启动成功，通过 NetFileIo 独占创建临时文件，
写入含0和高位的四字节后立即修改输入，读回原文，再与固定 SHA-256 对照。检查结果编号、长度、借用、消费、关闭及临时文件删除。Windows 直接枚举磁盘目录项核对大小写，POSIX 在句柄打开时用 lstat 核对含字面反斜杠的普通文件确实存在，反斜杠之前的目录名应不存在。普通可写打开、独占创建和临时打开须拒绝末尾分隔符，发布时同样检查源和目标，失败不能意外创建普通文件。POSIX 分支另用真实符号链接与 .. 验证打开、创建临时目录、按文件号发布及清理都发生在内核解析的父目录。 目录链接直接作为 OPEN_TEMPORARY 的父项，或需要直接在该链接下补建子目录时，应返回 NI_INVALID_STATE、ENOTDIR 和文件号 0。普通文件打开可经过已有目录链接，临时文件也可放在链接下已存在的普通子目录中。按路径发布缺失源须报告系统的文件不存在错误；独占创建、关闭后重开、写入和按文件号发布后，从目标独立读回应得到原始字节。以普通文件作为临时目录须报告目录类型错误；关闭临时文件时故意造成删除失败，须保留原生错误码。
句柄池只允许一个槽时，占满后 OPEN_NEW 须返回 NI_LIMIT_EXCEEDED、文件号为 0，目标路径仍不存在。释放槽后重试须能创建长度为 0 的文件；普通 CLOSE 保留文件，重复独占创建失败后独立读回原有三个字节，临时文件 CLOSE 后删除。Windows 同目录建立带尾点和普通命名的两个文件，按号发布须区分二者；普通路径也能访问同一文件时，以普通名打开并用不同的扩展拼写发布。按 Windows UTF-16 码元构造长路径并核对实际长度，即使测试根目录含大量汉字，去掉扩展路径前缀后仍须超过 MAX_PATH；随后检查独占临时创建、可写打开、发布及关闭清理。OPEN_WRITE 指向共享根须返回 NI_INVALID_STATE、ERROR_INVALID_NAME 和零文件号。若测试目录位于真实 UNC 共享，OPEN_READ 查询共享根下随机生成的未创建文件名，应返回 ERROR_FILE_NOT_FOUND 和零文件号。OPEN_NEW 指向缺失父目录或普通文件下的子项须返回零文件号，分别报告系统未找到错误或 ERROR_DIRECTORY，原父项状态保持。尾点文件发布时误传普通名称，须保留两份文件并收回文件号，再用该号查长度应返回 NI_NOT_FOUND。每项完成和停止各等待至多5秒；实际文件实例存在期间重设池必须被拒绝。NET_WORK_TEST_DIR 可指定相对或绝对可写目录，Windows 接受普通及扩展盘符或 UNC 路径；追加独占子目录和文件名后路径过长时，素材使用对应的扩展绝对路径。POSIX 保留目录名内的反斜杠。移动端使用设备运行器提供的临时目录。用例只在独占新建的子目录内写入文件；目录重名立即失败。断言失败也要先释放文件后端，再回收该目录。清理失败按用例失败报告。

8　瞬时　原生宿主桥。大块原始读回调与远端关闭连续发生时，32769字节在恢复读取后须按16384、16384、1三个长度完整交付；逐字节核对，确认只关闭一次。超过登记上限一字节须报告该连接输入错误。注册可控字节宿主，重复注册被拒绝。限制每轮导入、交付和通告预算，收到连接回调后显式恢复读取；
输入在原始回调返回后修改，观察者仍收到原始字节。最多八轮非阻塞 poll 检查连接、正文、唯一关闭顺序 CDX，
write 背压返回 NI_LIMIT_EXCEEDED。每个原始实例的 destroy 恰好一次。暂停时主动关闭须丢弃尚未交付的两段输入并得到 CX；对端正常结束后恢复读取须得到 CDX。用本轮等待上限核对预算为1时关闭连接的队列能继续排空，监听者的两个连接均能得到通告和唯一关闭通知；所有通知交付且无数据时允许等待。每轮只允许交付一次且同一连接同时持续收到正文与写完成时，读取方每次接纳正文后恢复读取，连续四组各两次 poll 均须各交付一次正文与可写。将连接索引节点额度设为零，v1 拨号须同步返回 NI_INVALID_STATE、清空连接号且不发业务通知。全部实例销毁后可以重新配置宿主池。分别将输入记录池、两字节正文所属的缓冲级限制为一个槽。监听接纳连接7和8后，暂停的连接7占住该槽，连接8输入正文时只能收到一次关闭，reason 为 NI_INVALID_STATE，detail 为 NI_LIMIT_EXCEEDED。迟到的关闭不能重复通知；恢复读取后连接7仍收到原始正文，主动关闭的 reason 为 NI_CANCELLED、detail 为0。随后同额度的新实例应再次接纳、交付正文并正常释放。

用例8另限制跨线程输入队列只容纳一条等待记录，并设置两个记录槽。队列满时受影响连接收到相同的额度诊断，已入队正文仍可交付。存活连接随后一条正文留在暂停邮箱、一条进入队列，这两条正文分别携带 0x31 和 0x72，须同时占用两个槽并按发送次序交付。原生平台的宿主线程还连续提交序号为 1 至 32 的正文并立即复用输入，所有者线程同时轮询并恢复读取，须逐条收到对应序号和原始首字节，关闭时仅收到一次终态。另让监听线程在消费连接5的正文时放行宿主生产者，依次登记6、7，并立即送来7的首段正文。每轮只交付一个通知，上层须依次收到5、6、7，恢复7后收到原始字节；主动关闭三条连接均须得到一次 NI_CANCELLED 且诊断为0。拨号另覆盖底层返回连接号7、尚未报告连接成功、宿主线程在连接邮箱首次登记期间报告错误91的顺序，预期无成功通知，恰好收到一次关闭，reason 为 NI_INVALID_STATE、detail 为91，最终套接字可销毁。

9　压力　活动会话和请求应答。真实协议线程完成应用握手，协商压缩并向通道传入指定类型和连接池参数。
在准备回调设置两个槽，再由公开句柄接口改为一个并发请求槽，两条业务线程同时竞争时只有一个请求成功，另一条返回 NI_LIMIT_EXCEEDED 并清空编号。发送含0及高位字节的正文，
应恰好收到一次同编号、产品、类型和正文的成功应答。
活动时拒绝 destroy 和更改工作者数，close 后等至多5秒。关闭回调恰好一次且发生在连接所属的工作线程，
回调中销毁被拒绝，业务线程在收敛后销毁成功。该通道覆盖执行者交接，不建立外部 TLS 连接。

10　瞬时　参数边界。核对四类配置的默认值。宿主输入和文件交接队列均预热128、上限65536，生产者记录数分别为128和4；独立队列和两个工作者命令队列预热64、上限-1、生产者记录数1024。五个对象或索引池均预热128、目录容量128、查询缓存为0。索引上限为65536；其他四池检查上限有限且能容纳预热，具体槽数随平台内部对象大小变化。队列维护间隔为64、维护预算为8、消费者让步间隔为4096、容量重试为4096次、退避为1毫秒；分散计数和可取消预约均关闭，增长及回收策略均为空。工作者命令预算为64、会话上限为-1、事件等待为100毫秒、本地回退等待为2毫秒，专属线程配置为空。宿主索引桶数为256，导入、交付、连续通告和维护预算分别为4096、256、32和16，竞争让步间隔为64。文件空闲等待为100毫秒、维护预算为16、摘要块为65536字节，专属线程配置为空。
分别检查宿主、文件、命令队列及调度预算。用启用分散计数及可取消预约的实际值队列投递并取回42，观察实际增长及回收策略回调。
零会话配额仅限制选定执行者，修改共享管理器默认线程配额会影响未显式指定线程配置的执行者。
仅有队列保留槽时，文件后端首次提交须报告 NI_LIMIT_EXCEEDED。单独拒绝无效文件唤醒池，再以默认池成功配置。校验请求池 -2 非法、-1 可用，退出前恢复共享配置。

11　压力　原生文件句柄交接。Windows 另把关联宿主完成端口的异步读句柄交给后端，提交后立即关闭原件；从三个字节的文件偏移 1 请求四字节，须只读回 00 35，从文件尾读应成功返回 0 字节，宿主完成端口须保持空队列。首次提交使用大小 65537，应返回 NI_INVALID_ARGUMENT；改正大小后重用原编号仍被拒绝，取得更大编号才能接纳。文件槽增长回调等到宿主关闭原件才放行；提交只读复制后立即关闭原件，仍须读回 e1 00 35。
单请求槽被未消费结果占满时，新请求须被拒绝；消费后用新编号成功。向只读副本写入不同字节，或用它发布到同目录的独立新目标，均须返回 NI_INVALID_STATE 和 ERROR_ACCESS_DENIED（Windows）或 EACCES（POSIX）。目标须仍不存在，独立打开源文件应读到原来的三个字节，查询已发布失败的旧文件号须返回 NI_NOT_FOUND。
传入描述符 -1 时须得到零文件号及 ERROR_INVALID_PARAMETER（Windows）或 EINVAL（POSIX）。等待上限5秒。

用例6还分别传入非法的并行事件池和串行计数池，预期均返回 NI_INVALID_ARGUMENT。并行槽位数设为 UINT32_MAX-1 时，串行连接仍返回其自身的参数错误，并行连接仍返回其命令池的容量错误。无宿主时设12秒重查间隔，命令和回收应在5秒超时前结束。
用例8另用确定性的宿主回调验证 randomBytes：空且零长成功，空指针非零长度及越界请求被拒绝，合法请求只写指定范围，宿主写入后报错时该范围归零。

12　压力　工作者等待失败。宿主 create 期间重设工作者数量应返回 NI_INVALID_STATE。两次各建一个工作者，均先完成握手和业务应答，再分别令事件宿主的 wait 返回失败、begin 抛出异常。核对 create、exchange、begin、wait 和 destroy 全在同一协议线程，两个宿主各销毁一次。每次客户端销毁后经 NetWork::configureTaskManager 验证库实际使用的线程登记表已经清空，覆盖静态库和 DLL 的所有权边界。回退上限设为12秒；宿主失效后通道仍可推进八步并等待其100毫秒截止，5秒内报告关闭，后续不用故障宿主开始新轮次或唤醒。每次只调用一次故障入口，会话收到唯一的 NI_INVALID_STATE 关闭原因；重连同一工作者被拒绝，生命周期线程仍能销毁句柄。

13　压力　服务发现器清理。服务发现器拒绝启动时保留 NI_CANCELLED。未释放的后台资源使 clientPoll 返回 NI_READY；放行后由原协议线程推进至少两次，未创建运输且用户回调数为零。收敛后可以改派和销毁。用例10另将共享登记表节点容量设为零，协议与文件的默认线程创建均须返回 NI_LIMIT_EXCEEDED。

14　压力　线程注销重试。使用 NetWork 的四个独立文件后端占满线程登记表的操作保护记录。关闭后的最后一个协议客户端在此期间销毁须返回 NI_LIMIT_EXCEEDED；文件后端保留可重试状态。另一 C 门面客户端在串行工作者上因非法平台号被拒绝，此时通过 C 门面改派和销毁均须返回 NI_LIMIT_EXCEEDED。放行后用原 C 句柄重新改派须成功，两种门面均须销毁成功并释放文件后端。另一个已退出作用域的文件后端交回待注销记录，最后应能重新配置要求登记表为空的管理器。

15　压力　无宿主握手超时。无事件宿主时将本地最长等待设为12秒。通道分八轮报告进展才完成接纳，服务端须成功解析一次 HELLO，保留 ACK。用单调时钟记录报告通道就绪及首次关闭的时间。在没有外部唤醒时，关闭原因须为 NI_TIMEOUT，间隔应不少于指定的100毫秒且不超过5秒，收敛后可销毁客户端。

16　压力　已交付的发送票据。用例16和17都从服务端向就绪客户端交付一条 DATA。首轮监听器返回 false，通道保留该帧；第二轮返回 true 后才可消费。两次回调都核对同一代次、产品号、请求号、消息类型及含零和高位值的三个原始字节。握手通知须报告4个请求和4096字节，回调代次与公开查询一致，关闭诊断为0。完成握手后分别调用 beginSendRequest 和 beginSendData，取得独立非零票据，再立即改写原始正文与帧。在通道背压和已接纳但尚未确认交付两个阶段，sendResult 均须返回 NI_READY。放行后通道收到原始字节和帧元数据，两张票据各只可领取一次 NI_OK，再查须返回 NI_NOT_FOUND。独立核对 RPC 应答正文与请求编号。再让两张未交付票据同时进入关闭流程，各自只能领取一次 NI_CANCELLED；只领一张时 pollGateway 应保持 NI_READY，第二张领完后才可收敛并释放。检查失败时也须收回已接纳票据并释放工作者。x64 静态测试的隔离副本分别模拟请求被拒、数据被拒和过早报告交付，三种情况均按预期退出 1，退出前线程登记数为 0。

17　压力　普通发送和主动取消。产品号 0 的服务连接应被拒绝并记录诊断，随后允许直连。两个独立连接分别使用并行 send 和串行 post。业务线程提交请求和 DATA 后立即重写输入，通道放行后应读到提交时的正文、帧字段和同编号 RPC 应答。协议回调在并行连接上调用普通 sendRequest、sendData 和带票据的 beginSendRequest、beginSendData 均应返回 NI_INVALID_STATE。带票据的两个入口还须清零独立的输出并登记本次错误。在串行连接上 postData 应成功。主动取消另一个预留号只产生一次 NI_RPC_CANCELLED 回调，重复取消返回 NI_NOT_FOUND。两条连接分别关闭。等 pollGateway 返回 NI_OK 后，以合法参数调用 configureSubmissionPools 的两个重载均须返回 NI_INVALID_STATE，随后销毁成功。

性能入口 --benchmark 单独运行。已准备但未连接的同一客户端，每次调用 gatewayState，累积结果防止删除工作量；
创建/销毁、打印均在计时区外。PlatformTest 预热、校准批量、取九批原始值并报告中位数和四分位数。
本次未运行基准；六个目标平台均缺少当前版本性能测试数据。状态读取、活动收发、TLS、文件吞吐应分别取样；
一次性配置、无业务操作的 getter 和 ABI 位宽无需单独测时。不同 SDK、位宽、构建模式和 CPU 的结果分开报告。

2026-11-29　Windows VS2013 v120 的 Win32 Debug、x64 Release 各用静态库和 DLL 运行 --cases 8,10，四组均通过。用例8的跨线程监听登记及拨号首次关闭场景在四种构建下各独立运行24次，均通过。用例2的双客户端配置隔离在四种配置下各另开32个进程验证，均通过。x64 Release 静态库隔离副本将宿主额度诊断改为 NI_NO_MEMORY，或将套接字关闭原因改为原始诊断，用例8均在核对 reason、detail 时失败并返回1。另一次在隔离副本中遗漏入队失败时的记录槽回收，用例8在要求两个槽再次同时可用时返回1。在 x64 Release 静态测试的隔离副本中，把双槽的第二个序号重复为第一个，或把跨线程序号改成倒序，用例8分别在核对对应消息时返回1。NetInterfaceTest 用例25负责直接验证队列和索引状态转换。

2026-11-28 至 2026-11-29　Windows VS2013 v120：Win32 Debug 静态库、Win32 Debug DLL、x64 Release 静态库、x64 Release DLL。
上述四种构建分别以 --all、--instant、--stress 和每个用例一个独立进程逐号执行，用例1～17全部通过。四种构建均用 NMake/CTest 验证：启动 CTest 前 PATH 只保留 Windows 系统目录。functional 批次各通过17项，总入口各通过一次，四个素材目录均无残留。生成的 Test.xml 按编号记录6项瞬时、11项压力和各自结果。四种构建还通过 CloudRebuild 的 only 入口，用已准备的依赖、分开的源码目录和 SDK 根目录重新发布。预期从指定 SDK 读取依赖，将库和消费头发布到同一 SDK，源码根目录不产生公共 include 或 lib。模板库 LockFreeQueue、LockFreeHashMap、LockFreeMap 由消费方实例化；四种构建在 SDK 的 lib 目录不提供这三个归档时也须能链接并执行全部用例。
用例6、8、9、12、13、15组合另在每种构建各启动300个独立进程，1200次均通过。用例14和16组合在每种构建各另启动80个独立进程，320次均通过。用例5和17的组合在每种构建另启动64个进程，256次均通过。用例11的 Windows 异步磁盘句柄、短读、EOF 与宿主完成端口检查在四种构建均通过。用例12在每个进程验证两次握手，观察到就绪后首次提交须立即接纳。
同版注释 main 在四种构建中均可单独编译运行。文件用例7和11另在含中文、拉丁及希腊字符的目录，以及单个名称含82个汉字的目录中运行，四种构建均通过且目录清理为空。在 170 至 300 个 UTF-16 码元的 12 种绝对目录长度下，普通及扩展盘符路径分别运行用例7和11，四种构建合计192项通过。纯 C 消费头在 Win32 和 x64 下以 C 编译器检查通过。用例7和11另在 x64 Release 静态构建验证了 13 种测试目录写法，含普通与扩展 UNC、本机扩展盘符、相对路径、尾分隔符和尾点父目录，26 项通过且无文件残留。
Linux、Linux ARM、macOS、Android、iOS 完整程序仅作源码与构建检查，未实机运行。另在 Windows 以 Clang 检查 C 与 C++ 的目标架构条件，覆盖 x86、x86_64、ARM 和 AArch64。Android ABI 标签冲突、Apple 架构标签冲突、Linux ARMv6、ARMv7-R、ARM32 软浮点、Linux 或 Android 的 ARM 大端、Android ARMv7-A 的硬浮点传参约定以及 C/C++ 目标系统、架构或端序不一致均应拒绝。在 Windows 上用 x86_64 iOS 模拟器格式的 Mach-O 文件检查两层动态依赖，App 的装载路径及 framework 的库标识和相互引用均须指向包内。重复打包应保留依赖，改用静态 SDK 后应清理旧框架。Windows Git Bash 另行以替身注入框架重名、装载改写、签名及替换故障，连同动态和静态发布共 11 项通过。原 App 或恢复备份须逐文件保留原内容，外部框架须完整。实际 Apple 签名、安装和启动未验证。
18号新增统一网关控制用例：在实际工作执行者完成业务握手后，逐个调用NetSender公共常驻启动、覆盖、stop、detach、destroy。进程内提供方没有外部共享网关，合法控制须返回NI_OK且不改变活动会话代次、就绪或关闭状态；非法枚举返回NI_INVALID_ARGUMENT。随后沿原会话完成实际请求、数据和取消，再按对象接口正常关闭。本用例不代表Android/iOS设备运行，也不把外部网关destroy解释为销毁手机上的全部会话。统一控制接口尚未实现时须报告失败，不跳过。

2026-12-04 Windows x64 Release：新增统一控制用例18实测通过。合法控制后真实已握手会话保持代次、就绪和后续收发，非法控制拒绝；此项没有Android/iOS实机结果，也不代表桌面Guard控制已实现。
*/

/** 在纯 C 翻译单元运行用例5，检查后释放本次创建的句柄
@return 0 表示成功，其他值为失败断言的行号
*/
extern "C" int NetWorkTestCTickets(void);

#ifndef __EMSCRIPTEN__
/** 在用例14的串行工作者上提交平台号为零的连接
@param [out] retained 输出 C 句柄，创建成功后由调用者负责最终销毁
@return 返回创建、配置失败或连接操作的实际结果，预期为 NI_INVALID_ARGUMENT
*/
extern "C" int32_t NetWorkTestCPrepareDestroyRetry(void** retained);

/** 在用例14通过 C 门面尝试销毁原句柄
@param [in] client 由本用例保留的有效句柄，错误后仍归调用者所有
@return C 门面的实际销毁结果
*/
extern "C" int32_t NetWorkTestCDestroy(void* client);

/** 在用例14通过 C 门面改派首次连接失败的工作者
@param [in] client 仍归用例所有的有效句柄
@return 旧执行者资源暂时不足时返回 NI_LIMIT_EXCEEDED，资源恢复后改派返回 NI_OK
*/
extern "C" int32_t NetWorkTestCReconfigureDispatch(void* client);
#endif

// 用例可临时替换的进程设置，可组合；在用例资源释放后按所选项恢复默认值
enum NetWorkTestProcessSettings
{
    // 协议执行者的事件宿主函数表
    NetWorkTestExecutionHost = 1,
    // 并行和串行工作者的配置及工作者数量
    NetWorkTestWorkerSettings = 2,
    // 文件和协议执行者共享的线程登记表
    NetWorkTestManagerSettings = 4,
    // 原生文件队列、池与线程配置
    NetWorkTestFileSettings = 8,
    // 字节宿主桥的索引、事件队列和池
    NetWorkTestHostSettings = 16
};

// 从同一登记生成显式编号，末项界限与所有已分配编号一起校验
enum NetWorkTestCaseId
{
#define NET_WORK_TEST_CASE(symbol, number, ...) symbol = number,
#define NET_WORK_TEST_NATIVE_CASE NET_WORK_TEST_CASE
#include "NetWorkTestCases.inc"
#undef NET_WORK_TEST_NATIVE_CASE
#undef NET_WORK_TEST_CASE
    // 正式用例的最大已分配编号，新增用例时更新
    NetWorkTestLastAssignedId = 18
};

// 用例运行成本分类，供调度和报告使用
enum NetWorkTestCaseType
{
    // 有限输入上的即时操作
    NetWorkTestInstant,
    // 并发、资源耗尽或需要等待的场景
    NetWorkTestStress
};

// 每个已分配编号的中文用例资料，字符串均为静态寿命
struct NetWorkTestCaseInfo
{
    // 对应详细说明和命令行的稳定编号
    NetWorkTestCaseId m_id;
    // 瞬时或压力
    NetWorkTestCaseType m_type;
    // 报告使用的功能名称
    const char* m_name;
    // 实际操作的场景
    const char* m_scenario;
    // 比较的独立预期
    const char* m_expected;
    // 当前目标是否提供该用例的执行入口
    bool m_enabled;
};

// 发布前配置回调的独立观察值
struct NetWorkPreparationProbe
{
public:
    // 用例持有的客户端，配置回调只在准备期间借用
    NetWorkSenderState* m_client;
    // 实际配置次数
    int m_calls;
    // 本轮配置应返回的值
    int32_t m_reply;
};

#ifndef __EMSCRIPTEN__

// 用于检查服务发现启动失败后的异步清理和执行者身份
struct NetWorkTestDiscovery : NetClientDiscovery, NetGatewayTransportFactory
{
public:
    // 生命周期线程观察清理状态后允许协议线程完成
    std::atomic<bool> m_release;
    // 执行者仍持有本次发现资源
    bool m_busy;
    // 已请求停止
    bool m_stopping;
    // 每次推进是否都回到启动线程
    bool m_correctOwner;
    // 停止请求已经收到并由生命周期线程放行后的推进次数
    unsigned m_pollsAfterRelease;
    // 发现入口被调用的次数
    unsigned m_starts;
    // 失败后意外进入运输创建的次数
    unsigned m_transports;
    // 调用 start 的协议线程
    std::thread::id m_owner;
    // 未接纳的连接意外发出的用户通知数
    std::atomic<unsigned> m_callbacks;

public:
    /** 准备一个受控的异步停止过程
    */
    NetWorkTestDiscovery();

    /** 记录启动发现的协议线程
    @param [in] seeds 候选地址
    @param [in] cache 缓存路径
    @param [in] tls TLS 配置
    @return 本测试发现器返回 NI_CANCELLED
    */
    virtual int32_t start(const std::vector<NetGatewayAddress>& seeds, const std::string& cache, const NetInterfaceTlsOptions& tls);

    /** 至少推进两次，且调用者放行后才报告停止
    @return 仍需推进时为真
    */
    virtual bool poll();

    /** 停止只设置意图，保留尚未完成的清理
    */
    virtual void shutdown();

    /** 观察后台收尾
    @return 已结束时为真
    */
    virtual bool stopped() const;

    /** 报告本次发现无法选择候选
    @param [out] point 选择失败时保持原值
    @return false
    */
    virtual bool choose(NetClientDiscoveryPoint& point);

    /** 接收失败的候选通知
    @param [in] point 本用例未选中候选
    */
    virtual void failed(const NetClientDiscoveryPoint& point);

    /** 记录意外的运输创建
    @return 空指针
    */
    virtual NetGatewayTransport* create();
};

// 由测试协议执行者独占的离线帧通道
struct NetWorkTestChannel : NetClientChannel
{
public:
    // 借用本代监听器至关闭通知，协议线程独占调用
    NetTransportListener* m_listener;
    // 实际服务端应用握手状态机
    std::unique_ptr<NetInterfaceHandshake> m_server;
    // 待交给客户端的响应帧
    NetInterfaceFrame m_reply;
    // 拥有响应正文到交付返回
    uint8_t m_encoded[32];
    // 协商后配置的压缩消息类型
    uint32_t m_compression;
    // 本通道在握手中通告的能力位
    uint32_t m_capabilities;
    // 本代是否已报告连接
    bool m_announced;
    // 本代是否已请求关闭
    bool m_closing;
    // 故障宿主用例让通道分轮完成关闭，最后按单调期限报告终态
    bool m_deferClose;
    // 已完成的本地关闭步骤
    unsigned m_closeTurns;
    // 允许报告关闭的单调毫秒，0 表示尚未登记
    uint64_t m_closeDeadline;
    // 应交付的关闭原因
    int32_t m_reason;
    // 通道实际收到的连接池控制预算
    uint32_t m_applied;
    // 执行连接操作的线程
    std::thread::id m_worker;

public:
    /** 建立静止测试通道
    */
    NetWorkTestChannel();

    /** 记录实际转发的连接池参数
    @param [in] config 已准备的池配置
    @return NI_OK
    */
    virtual int32_t configureConnectionPools(const NetConnectionPoolConfig& config);

    /** 记录已协商的唯一消息类型
    @param [in] peer 本代连接号
    @param [in] types 已协商的类型列表
    @param [in] count 类型个数
    @param [in] negotiated 压缩是否已协商
    @return NI_OK 或 NI_INVALID_ARGUMENT
    */
    virtual int32_t configureCompression(uint64_t peer, const uint32_t* types, uint32_t count, bool negotiated);

    /** 在执行者上建立服务端握手状态
    @param [in] address 测试地址
    @param [in] port 测试端口
    @param [in] tls 通道输入的 TLS 参数
    @param [in] target 客户端观察者
    @param [out] peer 本代连接号
    @return NI_OK
    */
    virtual int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& tls, NetTransportListener* target, uint64_t& peer);

    /** 交付待发送握手、应答或关闭通知
    @return 通道是否仍活动
    */
    virtual bool poll();

    /** 接纳握手或解析请求并准备独立应答
    @param [in] peer 本代连接号
    @param [in] frame 本次调用期间的完整帧
    @return NI_OK 或具体错误
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 报告当前连接的帧交付状态
    @param [in] peer 本代连接号
    @return NI_OK 或 NI_INVALID_ARGUMENT
    */
    virtual int32_t outputState(uint64_t peer) const;

    /** 登记关闭请求以供下一次推进交付
    @param [in] peer 本代连接号
    @param [in] error 关闭原因
    */
    virtual void close(uint64_t peer, int32_t error);

    /** 停止本代并交付终态
    */
    virtual void shutdown();
};

// 当前测试连接采用的业务提交方式
enum class NetWorkTestSubmissionCase
{
    // 并行执行者上的交付票据
    Tickets,
    // 并行执行者上的普通 send
    ParallelSend,
    // 串行执行者上的普通 post
    SerialPost
};

// 由测试线程分别放行接纳和交付，协议工作者验证实际发送的数据。
struct NetWorkTestTicketChannel : NetWorkTestChannel, NetSessionListener
{
public:
    // 放行前通道拒绝接纳正文，调用者可以复用已提交的输入。
    std::atomic<bool> m_admit;
    // 协议线程确实尝试发送 REQUEST 并因未放行而拒收。
    std::atomic<bool> m_requestRefused;
    // 协议线程确实尝试发送 DATA 并因未放行而拒收。
    std::atomic<bool> m_dataRefused;
    // 通道接纳的业务输出数。
    std::atomic<unsigned> m_sent;
    // 本轮已确认本地交付的输出数。
    std::atomic<unsigned> m_delivered;
    // 业务应答数，关闭后核对唯一性。
    std::atomic<unsigned> m_replies;
    // 校验应答正文后记录的本地请求号。
    std::atomic<uint64_t> m_replyId;
    // 关闭时收到取消应答的本地请求号。
    std::atomic<uint64_t> m_cancelledId;
    // 收到协议关闭通知后发布原因，再从生命周期线程检查未读票据。
    std::atomic<int32_t> m_closeReason;
    // 普通提交用例在连接前设置，供协议回调调用，其他用例保持为空。
    NetWorkSenderState* m_callbackClient;
    // 并行连接用此有效预留号检查回调内的 send；串行连接保持零并使用 post。
    std::atomic<uint64_t> m_callbackRequest;
    // 回调若意外取得票据，将其交给生命周期线程收取终态；两个槽分别对应请求和 DATA。
    std::atomic<uint64_t> m_callbackTickets[2];
    // 回调尝试的普通提交和带票据提交均符合本连接的线程约定。
    std::atomic<bool> m_callbackOk;
    // 协议线程记录的就绪代次，工作者退出后与公开查询结果核对。
    uint64_t m_readyGeneration;
    // 同一入站帧交给业务监听器的次数，第一次拒收，第二次接纳。
    unsigned m_frameCalls;
    // 所有业务通知的代次、协商参数、帧内容和关闭诊断均符合预期。
    bool m_notificationsValid;
    // 通道只有在调用栈向下返回接纳后才发布消费完成。
    std::atomic<bool> m_inboundConsumed;

public:
    /** 将通道的接纳、交付和回调观察值置为初始状态
    */
    NetWorkTestTicketChannel();

    /** 推进握手与应答；启用数据能力时，在监听器接纳前保留同一条入站 DATA。
    @return 通道是否仍活动
    */
    virtual bool poll();

    /** 校验请求和数据帧，放行前不产生发送副作用
    @param [in] peer 本代连接号
    @param [in] frame 此次发送借用的帧
    @return 背压、输入错误或 NI_OK
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 根据测试端的交付确认报告通道输出状态
    @param [in] peer 本代连接号
    @return NI_OK、NI_READY 或连接号错误
    */
    virtual int32_t outputState(uint64_t peer) const;

    /** 接收握手通知，提交者通过公开门面观察就绪
    @param [in] generation 已就绪会话的代次
    @param [in] requests 协商的请求数量
    @param [in] chunk 协商的块字节数
    */
    virtual void onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 核对业务应答后登记请求号
    @param [in] generation 应答所属的会话代次
    @param [in] requestId 与提交者的预留号核对的请求号
    @param [in] product 应答产品号
    @param [in] type 应答消息类型
    @param [in] status 业务结果码
    @param [in] bytes 仅通知期间借用的应答正文
    @param [in] size 正文字节数
    */
    virtual void onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 接收入站事件
    @param [in] generation 本次会话代次
    @param [in] frame 仅本次通知借用的入站帧
    @return true 表示接纳
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 接收关闭通知，生命周期线程另行等待收敛
    @param [in] generation 已关闭的会话代次
    @param [in] reason 关闭原因
    @param [in] detail 下层诊断码
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);
};

// 原生无事件宿主的测试通道。分轮完成连接准备，接纳 HELLO 后保留服务端应答。
struct NetWorkTestSilentChannel : NetWorkTestChannel
{
public:
    // 启动至交付可用通知需要的本地推进轮次
    unsigned m_preparationTurns;
    // 服务端成功接纳的 HELLO 数量
    unsigned m_hellos;
    // 报告通道就绪前的单调毫秒，据此检查本代超时下限
    uint64_t m_announcedAt;
    // 首次收到关闭请求的单调毫秒
    uint64_t m_closedAt;

public:
    /** 建立从第一轮开始推进的测试通道
    */
    NetWorkTestSilentChannel();

    /** 每次准备都有进展，准备完成后让客户端自己的握手期限驱动下一轮
    @return 通道仍活动时为真
    */
    virtual bool poll();

    /** 关闭完成通知已可交付，要求再推进一次
    @param [in] peer 本代连接号
    @param [in] error 关闭原因
    */
    virtual void close(uint64_t peer, int32_t error);

    /** 由服务端验证帧并记录实际接纳的 HELLO 数量
    @param [in] peer 通道连接号
    @param [in] frame 本次借用的协议帧
    @return 服务端实际处理结果
    */
    virtual int32_t send(uint64_t peer, const NetInterfaceFrame& frame);
};

// 活动会话的终态和线程观察值
struct NetWorkSessionProbe
{
public:
    // 待验证的客户端
    NetWorkClientHandle m_handle;
    // 实际关闭回调线程
    std::thread::id m_callback;
    // 回调内销毁的返回码
    int32_t m_release;
    // 关闭回调次数
    int m_closed;
    // 生命周期线程在会话收敛后核对的终态原因
    int32_t m_closeReason;
    // 本代业务结果中的请求编号
    uint64_t m_resultId;
    // 收到的回调总数，含校验失败的回调
    std::atomic<int> m_replies;
    // 结果内容不符合预期的次数，在对应回调计数发布前累加
    int m_invalidReplies;

public:
    /** 初始化本例计数和线程观察值
    */
    NetWorkSessionProbe();
};
#endif

// 进程内的离线字节宿主，为套接字保存回调表，销毁套接字后清空借用
struct NetWorkTestHost
{
public:
    // 原始桥上下文
    void* m_observer;
    // 连接通知入口
    NetHostConnected m_connected;
    // 输入通知入口
    NetHostData m_data;
    // 成功写入后由下一轮宿主 poll 报告可写。
    NetHostWritable m_writable;
    // 为一次异步拨号保留连接号，原始 connect 中不立即发出 connected。
    bool m_deferConnected;
    // 双向传输场景接纳写入，其余场景保留背压。
    bool m_acceptWrite;
    // 下一轮待交付写完成通知的连接号，0 表示无。
    uint64_t m_completedWrite;
    // 关闭通知入口
    NetHostClosed m_closed;
    // 宿主是否处于活动状态
    bool m_active;
    // 当前宿主实例登记的连接数，监听和直连分别维护。
    uint32_t m_peers;
    // 已销毁的实例数
    int m_destroyed;
};

// 在套接字执行者上记录回调次序，断言在 poll 返回后读取
struct NetWorkTestObserver : NetHostSocketListener
{
public:
    // 本轮接纳的连接、正文和终态标记
    std::string m_events;
    // 逐条记录上层实际看到的连接号，供跨线程登记用例核对。
    std::vector<uint64_t> m_connectedIds;
    // 每次终态对应的连接号，与原因和诊断使用相同下标。
    std::vector<uint64_t> m_closedIds;
    // 待交付正文的第二个字节，按发送次序登记。普通正文默认使用零。
    std::deque<uint8_t> m_expectedTags;
    // 与关闭事件同序记录对外原因和底层诊断，均只在轮询执行者上访问。
    std::vector<int32_t> m_closeReasons;
    // 第 i 个诊断与第 i 个关闭原因对应。
    std::vector<int32_t> m_closeDetails;

public:
    /** 记录连接完成
    @param [in] peer 宿主连接号
    */
    virtual void onConnected(uint64_t peer);

    /** 检查输入副本并记录接纳顺序
    @param [in] peer 宿主连接号
    @param [in] bytes 本次借用的正文
    @param [in] size 正文字节数
    */
    virtual void onData(uint64_t peer, const uint8_t* bytes, uint32_t size);

    /** 接收宿主可写提示
    @param [in] peer 宿主连接号
    */
    virtual void onWritable(uint64_t peer);

    /** 记录唯一关闭序号
    @param [in] peer 宿主连接号
    @param [in] reason 关闭原因
    @param [in] detail 宿主诊断码
    */
    virtual void onClosed(uint64_t peer, int32_t reason, int32_t detail);
};

// 记录跨原始读取边界的协议观察，用于核对暂停、恢复和关闭时的有效字节顺序。
struct NetWorkTestStreamObserver : NetWorkTestObserver
{
public:
    // 每次 onData 实际交付的协议分段字节数，按交付顺序记录。
    std::vector<uint32_t> m_sizes;
    // 所有交付的字节，依序复制以便在回调返回后核对。
    std::vector<uint8_t> m_bytes;

    /** 复制本次协议可见的分段并记录其顺序
    @param [in] peer 本次交付的宿主连接号
    @param [in] bytes,size 回调期间有效的字节及长度
    */
    virtual void onData(uint64_t peer, const uint8_t* bytes, uint32_t size);
};