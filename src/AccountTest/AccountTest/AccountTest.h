#pragma once
/** Account客户端测试：只消费公开SDK；账号服务器业务与SQL测试由AccountServerTest负责。
    运行：AccountTest --cases 1-6。无参数、编号列表和范围由PlatformTest解析。
    用例1：36项既有客户端检查，涵盖64位请求号、连接换代、在途上限、迟到响应、
    密码/令牌脱敏、会话撤销和改密验证。消息由测试独立构造，不连接数据库。
    预期：每项返回值、状态及授权字节符合公开合同；任一检查不符均失败。
    平台：同一C++用例面向Windows/Linux/Linux ARM/macOS/Android/iOS/Wasm；
    独立JS模块附加检查：node AccountModuleTest.js <wasm32-SDK> <wasm64-SDK>。
    运行方式、执行平台与结果见本头文件末尾。
*/

/** 通过公开Account接口执行客户端回归
@return 0通过，非零为失败检查号
*/
int RunAccountClientRegression();

/** 从纯 C 翻译单元执行公开头文件及生命周期检查
@return 0通过，非零为失败检查号
*/
extern "C" int RunAccountPureC(void);

/*
1. AccountTest不需要网络或数据库。
准备同ABI的Account、PlatformTest及其依赖，Windows用AccountTest.vcxproj编译，其他目标使用本工程CMake与已准备SDK。执行：
AccountTest.exe --cases 1-6
Wasm测试构建生成AccountTest.js后由支持目标ABI的Node执行同样参数。单独验证已发布到私有SDK的独立Account模块：
node src/AccountTest/AccountTest/AccountModuleTest.js <wasm32-SDK根> <wasm64-SDK根>
该JS仅为测试宿主，不是Account运行时依赖或构建脚本。


2026-12-06
2. AccountTest独立客户端结果。
稳定ID1：原库内36项账号状态、脱敏、代次、迟到响应及授权检查迁入客户端测试。
ID2：只提供post的发送器、并行send选择、空client拒绝、提交返回前同步完成。
ID3：64轮交替容量拒绝/抛异常、仅取消原号一次、无残留等待槽、取消后继续使用、禁止等待中换绑。
ID4：公开C ABI参数、错误产品、连接换代及最多16条在途。
ID5：八个独立owner各10000请求，共80000请求；原生使用八测试线程，Wasm使用单线程八owner同量交错，不宣称Wasm多线程。
ID6：真正的.c编译单元仅包含AccountAPI.h；生命周期、短缓冲不占等待槽及取消NOT_FOUND。
Windows x64、Node Wasm32和Node Memory64分别6/6通过。日志：src/temp/Account/modernization-20261206/native-client-complete-run.log、wasm32-test-complete-run.log、wasm64-test-complete-run.log。
独立模块附加AccountModuleTest.js在两个SDK均通过：生成JS/Wasm摘要匹配、无NetPeer/NetSender私有导出或隐式runtime绑定，三个产品分别创建，完整高位uint64代次/请求号，容量探测/短缓冲不登记，取消唯一终态及断代拒绝。日志wasm-module-final.log。Account先于任何网络初始化也能创建，不提供NetClientManager启动能力。
*/