#ifndef BATCH_PRINTER_CATALOG_H
#define BATCH_PRINTER_CATALOG_H

#include "BatchPrinterCoreConfig.h"
#include "BatchPrinterModels.h"
#include <map>

/** Core内部文件清单；由单一逻辑线程调用，不含GUI、文件IO或打印驱动
持有条目和批次状态，外部只接收值快照；异常由异步Core边界转换
*/
class BatchPrinterCatalog
{
public:
    /** 初始化安全空状态，不获取业务资源
    @return 无
    */
    BatchPrinterCatalog();

    /** 初始化清单容量；重复初始化不覆盖已有状态
    @param [in] config 已校验或待校验的配置，按值复制需要的字段
    @return 成功、参数无效或状态不允许
    */
    BatchPrinterResult init(const BatchPrinterCoreConfig& config);

    /** 释放全部清单数据；调用前必须收敛使用清单的任务
    @return 无
    */
    void uninit();

    /** 追加已由文件系统适配层核验的文件，整次异常不提交部分清单修改
    @param [in] files 值对象列表，路径键必须由同一平台规范化规则产生
    @param [in] defaults 仅对本次新增文件应用的份数与方向
    @param [out] report 非空；每项新增、重复或拒绝结果，成功返回时替换
    @return 请求结果；单项错误通过report返回
    */
    BatchPrinterResult append(const std::vector<BatchPrinterFileInfo>& files,
        const BatchPrinterFileOptions& defaults, std::vector<BatchPrinterImportItem>* report);

    /** 修改指定文件的打印勾选，不影响GUI选中行
    @param [in] fileIds 需要修改的稳定ID；任一不存在则整次不修改
    @param [in] checked 新勾选状态
    @return 实际修改结果
    */
    BatchPrinterResult setChecked(const std::vector<uint64_t>& fileIds, bool checked);

    /** 应用份数及方向；空ID列表表示当前所有行
    @param [in] fileIds GUI选中行的稳定ID，不使用打印勾选代替选中行
    @param [in] options 已校验或待校验的每文件设置
    @return 实际修改结果
    */
    BatchPrinterResult applyOptions(const std::vector<uint64_t>& fileIds,
        const BatchPrinterFileOptions& options);

    /** 重排显示及后续批次顺序，保持稳定ID及每行设置
    @param [in] mode 名称、类型或修改时间升序
    @return 实际排序结果
    */
    BatchPrinterResult sort(BatchPrinterSortMode mode);

    /** 复制当前顺序的完整值快照，不泄露内部可写引用
    @param [out] files 非空，成功时替换
    @param [out] revision 非空，清单变更版本
    @return 实际读取结果
    */
    BatchPrinterResult snapshot(std::vector<BatchPrinterFileEntry>* files, uint64_t* revision) const;

    /** 获取稳定ID对应文件；预览读取不改变清单状态
    @param [in] fileId 需要查询的稳定ID
    @param [out] entry 非空，成功时复制条目
    @return 实际查询结果
    */
    BatchPrinterResult getFile(uint64_t fileId, BatchPrinterFileEntry* entry) const;

    /** 固定当前勾选清单与参数并进入忙碌状态，不提交任何系统打印任务
    @param [in] settings 本批次固定的公共打印设置
    @param [out] batch 非空，成功时输出新的批次快照
    @return 成功、未选择文件、参数无效或忙碌
    */
    BatchPrinterResult beginBatch(const BatchPrinterPrintSettings& settings,
        BatchPrinterBatchSnapshot* batch);

    /** 写入本批文件的执行状态；禁止过期批次或重复终态覆盖
    @param [in] batchId 当前批次身份
    @param [in] fileId 本批次中的文件稳定ID
    @param [in] status 新处理或终态
    @param [in] result 实际操作结果；提交系统成功才传Success和Submitted
    @param [in] detail UTF-8动态错误说明
    @return 实际修改结果
    */
    BatchPrinterResult updateBatchFile(uint64_t batchId, uint64_t fileId,
        BatchPrinterFileStatus status, BatchPrinterResult result, const std::string& detail);

    /** 所有在途提交收敛后结束批次；尚未执行项标记取消
    @param [in] batchId 当前批次身份
    @return 成功、过期批次或仍有处理中条目
    */
    BatchPrinterResult finishBatch(uint64_t batchId);

private:
    /** 检查是否允许修改清单
    @return 成功、未初始化或忙碌
    */
    BatchPrinterResult canEdit() const;

    /** 校验ID列表，保证批量修改不会修改一半才发现无效ID
    @param [in] fileIds 待校验ID，允许空集合
    @return 全部存在返回成功
    */
    BatchPrinterResult validateIds(const std::vector<uint64_t>& fileIds) const;

private:
    // 是否成功初始化
    bool m_initialized;
    // 配置的最大文件数
    uint32_t m_maxFiles;
    // 下一个文件身份，uninit前不复用
    uint64_t m_nextFileId;
    // 下一个批次身份
    uint64_t m_nextBatchId;
    // 当前批次，0表示可编辑
    uint64_t m_activeBatchId;
    // 清单状态版本
    uint64_t m_revision;
    // 稳定ID拥有的条目
    std::map<uint64_t, BatchPrinterFileEntry> m_files;
    // 规范化完整路径到稳定ID的索引
    std::map<std::string, uint64_t> m_pathIds;
    // 当前显示和批次顺序
    std::vector<uint64_t> m_order;
    // 当前批次中的身份集合
    std::vector<uint64_t> m_batchFiles;
};

#endif