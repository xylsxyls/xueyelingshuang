#ifndef BATCH_PRINTER_CORE_C_H
#define BATCH_PRINTER_CORE_C_H

#include "BatchPrinterCoreMacro.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 独立实例句柄；只能由创建它的DLL释放 */
typedef struct BatchPrinterCoreCContext* BpcHandle;

/** 异步命令；输入字符串均为UTF-8 */
enum BpcCommandType
{
    BpcImportFiles = 1,
    BpcScanDirectory = 2,
    BpcSetChecked = 3,
    BpcApplyOptions = 4,
    BpcSort = 5,
    BpcRefreshPrinters = 6,
    BpcPreview = 7,
    BpcPrint = 8,
    BpcOpenForEditing = 9,
    BpcSnapshot = 10
};

/** Completed才代表请求实际结束 */
enum BpcEventType
{
    BpcCompleted = 1,
    BpcProgress = 2,
    BpcShutdownCompleted = 3
};

/** 初始化配置；先通过BpcDefaultConfig填默认值 */
typedef struct BpcConfig
{
    // 结构字节数，必须与当前DLL一致
    uint32_t size;
    // 最大清单项数
    uint32_t maxFiles;
    // 最大扫描目录项数
    uint32_t maxScanEntries;
    // 最大页面像素数
    uint64_t maxPagePixels;
} BpcConfig;

/** 所有输入在BpcSubmit返回之前复制；不可借用内部STL */
typedef struct BpcCommand
{
    // 结构字节数
    uint32_t size;
    // BpcCommandType
    int32_t type;
    // 单文件稳定身份
    uint64_t fileId;
    // 拖入的绝对路径数组
    const char* const* paths;
    // 路径数量
    uint32_t pathCount;
    // 批量修改的稳定身份数组，应用设置时空数组代表全部行
    const uint64_t* fileIds;
    // 身份数量
    uint32_t fileIdCount;
    // 扫描目录绝对路径
    const char* directory;
    // 打印机身份
    const char* printer;
    // 递归扫描或打印勾选，0/1
    int32_t flag;
    // 份数，1至99
    uint32_t copies;
    // 纵向0、横向1
    int32_t orientation;
    // 名称0、类型1、修改时间2
    int32_t sortMode;
    // 单面0、长边1、短边2
    int32_t duplex;
    // 黑白0、彩色1
    int32_t color;
    // 文件提交间隔毫秒，0至120000
    uint32_t intervalMs;
    // 预览页码，从0开始
    uint32_t pageIndex;
    // 预览DPI，默认96
    uint32_t dpi;
} BpcCommand;

/** 文件快照，字符串借用至当前回调返回 */
typedef struct BpcFile
{
    // 稳定文件身份
    uint64_t id;
    // 完整路径
    const char* path;
    // 文件名
    const char* name;
    // 小写扩展名
    const char* extension;
    // 字节数
    uint64_t sizeBytes;
    // 打印勾选
    int32_t checked;
    // 打印份数
    uint32_t copies;
    // 方向
    int32_t orientation;
    // BatchPrinterFileStatus
    int32_t status;
    // BatchPrinterResult
    int32_t result;
} BpcFile;

/** 打印机信息 */
typedef struct BpcPrinter
{
    // UTF-8打印机身份
    const char* id;
    // 是否系统默认设备
    int32_t isDefault;
} BpcPrinter;

/** 回调结果；所有缓冲仅借用到回调返回，需要保留必须复制 */
typedef struct BpcEvent
{
    // BpcEventType
    int32_t type;
    // 原命令类型
    int32_t command;
    // 请求身份，关闭事件为0
    uint64_t requestId;
    // 清单版本
    uint64_t revision;
    // BatchPrinterResult
    int32_t result;
    // UTF-8说明
    const char* message;
    // Completed 提供当前清单。打印 Progress 首次提供等待清单，逐项回调仅提供有变化的行。
    const BpcFile* files;
    // 文件数
    uint32_t fileCount;
    // 打印机列表
    const BpcPrinter* printers;
    // 打印机数
    uint32_t printerCount;
    // 顶向下、alpha为255的BGRA像素
    const unsigned char* pixels;
    // 像素宽
    int32_t width;
    // 像素高
    int32_t height;
    // 每行字节数
    int32_t stride;
    // 文档页数
    uint32_t pageCount;
    // 进度完成数
    uint32_t completed;
    // 进度总数
    uint32_t total;
} BpcEvent;

/** 后台结果回调，不直接操作UI或在回调内同步销毁Core
@param [in] userData 上下文，保持至BpcDestroy返回
@param [in] event 只借用至回调返回
@return 无，不允许异常穿出
*/
typedef void (*BpcEventCallback)(void* userData, const BpcEvent* event);

/** 填充默认配置
@param [out] config 非空
@return BatchPrinterResult，0成功
*/
BatchPrinterCoreAPI int32_t BpcDefaultConfig(BpcConfig* config);

/** 填充默认命令
@param [out] command 非空
@return BatchPrinterResult，0成功
*/
BatchPrinterCoreAPI int32_t BpcDefaultCommand(BpcCommand* command);

/** 创建独立实例及有界线程，失败回滚
@param [in] config 非空，按值复制
@param [in] callback 非空结果函数
@param [in] userData 借用到销毁完成，可空
@param [out] handle 非空，失败置空
@return BatchPrinterResult，0成功
*/
BatchPrinterCoreAPI int32_t BpcCreate(const BpcConfig* config, BpcEventCallback callback,
    void* userData, BpcHandle* handle);

/** 接受命令；真正结果通过Completed，忙碌时不堆积不可重入操作
@param [in] handle 有效实例
@param [in] command 非空，所有指针内容同步复制
@param [out] requestId 非空，失败为0
@return 0已接受，其余拒绝原因
*/
BatchPrinterCoreAPI int32_t BpcSubmit(BpcHandle handle, const BpcCommand* command, uint64_t* requestId);

/** 请求协作取消，预览不改勾选，打印不撤回已提交作业
@param [in] handle 有效实例
@param [in] requestId 当前请求身份
@return 0已接受，实际终态仍回调
*/
BatchPrinterCoreAPI int32_t BpcCancel(BpcHandle handle, uint64_t requestId);

/** 异步开始退出，完成后回调ShutdownCompleted
@param [in] handle 有效实例
@return 0接受或已退出
*/
BatchPrinterCoreAPI int32_t BpcRequestShutdown(BpcHandle handle);

/** 同模块释放，ShutdownCompleted后在宿主收尾阶段调用，不在回调内调用
@param [in] handle 可空；禁止并发访问和重复释放
@return 无
*/
BatchPrinterCoreAPI void BpcDestroy(BpcHandle handle);

/** 获取UTF-8错误说明，未知错误也有兜底
@param [in] result 错误码
@return 只读借用字符串，有效至模块卸载
*/
BatchPrinterCoreAPI const char* BpcResultText(int32_t result);

#ifdef __cplusplus
}
#endif

#endif
