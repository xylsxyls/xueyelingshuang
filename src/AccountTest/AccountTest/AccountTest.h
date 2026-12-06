#pragma once
/** Account客户端测试：只消费公开SDK；账号服务器业务与SQL测试由AccountServerTest负责。
    运行：AccountTest --cases 1-6。无参数、编号列表和范围由PlatformTest解析。
    用例1：36项既有客户端检查，涵盖64位请求号、连接换代、在途上限、迟到响应、
    密码/令牌脱敏、会话撤销和改密验证。消息由测试独立构造，不连接数据库。
    预期：每项返回值、状态及授权字节符合公开合同；任一检查不符均失败。
    平台：同一C++用例面向Windows/Linux/Linux ARM/macOS/Android/iOS/Wasm；
    独立JS模块附加检查：node AccountModuleTest.js <wasm32-SDK> <wasm64-SDK>。
    实际执行平台、日期和结果见 common/AccountServer/测试文档.txt。
*/

/** 通过公开Account接口执行客户端回归
@return 0通过，非零为失败检查号
*/
int RunAccountClientRegression();

/** 从纯 C 翻译单元执行公开头文件及生命周期检查
@return 0通过，非零为失败检查号
*/
extern "C" int RunAccountPureC(void);