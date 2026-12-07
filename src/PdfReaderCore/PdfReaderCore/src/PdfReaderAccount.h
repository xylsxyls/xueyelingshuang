#pragma once
#include "PdfReaderCoreMacro.h"
#include "PdfReaderCoreAccountTypes.h"
#include <memory>

class PdfReaderAccountTask;

/** 无Qt账号接入门面。Account维护全部账号规则，本类只负责调用、任务与展示副本
*/
class PdfReaderCoreAPI PdfReaderAccount
{
public:
    /** 构造未启动门面，不在构造中创建线程
    */
    PdfReaderAccount();
    /** 平台入口在启动任何账号实例前注入原生字节宿主和强随机
    @param [in] functions v1表及借用context，存活至所有实例回收
    @return NetInterfaceResult，桌面IPC构建明确返回不支持
    */
    static int32_t configureNetworkHost(const NetHostFunctions* functions);
    /** 所有GUI生产者停止后销毁；仍有线程时完成最终回收
    */
    ~PdfReaderAccount();
    /** 复制启动参数并登记到共享网关执行者，返回AccountResult
    */
    int32_t start(const PdfReaderCoreAccountConfig& config);
    /** 异步提交动作；参数调用期间借用，接纳后由内部副本持有并擦除密码
    */
    int32_t submit(uint32_t action, const char* login, const char* password, const char* answer);
    /** 取得已核对代次的展示副本，返回AccountResult
    */
    int32_t snapshot(PdfReaderCoreAccountSnapshot& snapshot);
    /** 停止接纳并唤醒网络任务；不等待
    */
    void stop();
    /** 非GUI最终回收本实例的会话，不能与submit/start并发
    */
    void finish();

private:
    PdfReaderAccount(const PdfReaderAccount&);
    PdfReaderAccount& operator=(const PdfReaderAccount&);
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4251)
#endif
    std::shared_ptr<PdfReaderAccountTask> m_task;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
};