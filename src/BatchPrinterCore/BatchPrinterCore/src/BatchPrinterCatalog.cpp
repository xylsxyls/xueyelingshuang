#include "BatchPrinterCatalog.h"
#include <algorithm>
#include <limits>

BatchPrinterCatalog::BatchPrinterCatalog() :
m_initialized(false),
m_maxFiles(0),
m_nextFileId(1),
m_nextBatchId(1),
m_activeBatchId(0),
m_revision(0)
{

}

BatchPrinterResult BatchPrinterCatalog::init(const BatchPrinterCoreConfig& config)
{
    if (m_initialized)
    {
        return BatchPrinterInvalidState;
    }
    if (!config.isValid())
    {
        return BatchPrinterInvalidArgument;
    }
    m_maxFiles = config.m_maxFiles;
    m_initialized = true;
    return BatchPrinterSuccess;
}

void BatchPrinterCatalog::uninit()
{
    m_files.clear();
    m_pathIds.clear();
    m_order.clear();
    m_batchFiles.clear();
    m_maxFiles = 0;
    m_nextFileId = 1;
    m_nextBatchId = 1;
    m_activeBatchId = 0;
    m_revision = 0;
    m_initialized = false;
}

BatchPrinterResult BatchPrinterCatalog::canEdit() const
{
    if (!m_initialized)
    {
        return BatchPrinterNotInitialized;
    }
    if (m_activeBatchId != 0)
    {
        return BatchPrinterBusy;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::validateIds(const std::vector<uint64_t>& fileIds) const
{
    for (size_t index = 0; index < fileIds.size(); ++index)
    {
        if (m_files.find(fileIds[index]) == m_files.end())
        {
            return BatchPrinterNotFound;
        }
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::append(const std::vector<BatchPrinterFileInfo>& files,
    const BatchPrinterFileOptions& defaults, std::vector<BatchPrinterImportItem>* report)
{
    const BatchPrinterResult editable = canEdit();
    if (editable != BatchPrinterSuccess)
    {
        return editable;
    }
    if (report == nullptr || !defaults.isValid())
    {
        return BatchPrinterInvalidArgument;
    }
    if (files.size() > m_maxFiles)
    {
        return BatchPrinterLimitExceeded;
    }
    // 在本地副本完成全部分配，异常不能破坏路径索引与条目的一致性
    std::map<uint64_t, BatchPrinterFileEntry> updatedFiles(m_files);
    std::map<std::string, uint64_t> updatedPaths(m_pathIds);
    std::vector<uint64_t> updatedOrder(m_order);
    std::vector<BatchPrinterImportItem> updatedReport;
    updatedReport.reserve(files.size());
    uint64_t nextId = m_nextFileId;
    bool changed = false;
    for (size_t index = 0; index < files.size(); ++index)
    {
        const BatchPrinterFileInfo& info = files[index];
        BatchPrinterImportItem item;
        item.m_path = info.m_path;
        const std::map<std::string, uint64_t>::const_iterator existing = updatedPaths.find(info.m_pathKey);
        if (info.m_path.empty() || info.m_pathKey.empty() || info.m_name.empty() ||
            info.m_path.find('\0') != std::string::npos || info.m_pathKey.find('\0') != std::string::npos)
        {
            item.m_result = BatchPrinterInvalidArgument;
        }
        else if (info.m_type < BatchPrinterFilePdf || info.m_type > BatchPrinterFileExcel)
        {
            item.m_result = BatchPrinterUnsupportedFormat;
        }
        else if (existing != updatedPaths.end())
        {
            item.m_fileId = existing->second;
            item.m_result = BatchPrinterDuplicate;
        }
        else if (updatedFiles.size() >= m_maxFiles || nextId == (std::numeric_limits<uint64_t>::max)())
        {
            item.m_result = BatchPrinterLimitExceeded;
        }
        else
        {
            BatchPrinterFileEntry entry;
            entry.m_fileId = nextId++;
            entry.m_info = info;
            entry.m_options = defaults;
            updatedFiles.insert(std::make_pair(entry.m_fileId, entry));
            updatedPaths.insert(std::make_pair(info.m_pathKey, entry.m_fileId));
            updatedOrder.push_back(entry.m_fileId);
            item.m_fileId = entry.m_fileId;
            changed = true;
        }
        updatedReport.push_back(item);
    }
    m_files.swap(updatedFiles);
    m_pathIds.swap(updatedPaths);
    m_order.swap(updatedOrder);
    report->swap(updatedReport);
    m_nextFileId = nextId;
    if (changed)
    {
        ++m_revision;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::setChecked(const std::vector<uint64_t>& fileIds, bool checked)
{
    const BatchPrinterResult editable = canEdit();
    if (editable != BatchPrinterSuccess)
    {
        return editable;
    }
    const BatchPrinterResult validated = validateIds(fileIds);
    if (validated != BatchPrinterSuccess)
    {
        return validated;
    }
    bool changed = false;
    for (size_t index = 0; index < fileIds.size(); ++index)
    {
        BatchPrinterFileEntry& entry = m_files.find(fileIds[index])->second;
        if (entry.m_checked != checked)
        {
            entry.m_checked = checked;
            changed = true;
        }
    }
    if (changed)
    {
        ++m_revision;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::applyOptions(const std::vector<uint64_t>& fileIds,
    const BatchPrinterFileOptions& options)
{
    const BatchPrinterResult editable = canEdit();
    if (editable != BatchPrinterSuccess)
    {
        return editable;
    }
    if (!options.isValid())
    {
        return BatchPrinterInvalidArgument;
    }
    const BatchPrinterResult validated = validateIds(fileIds);
    if (validated != BatchPrinterSuccess)
    {
        return validated;
    }
    const std::vector<uint64_t>& targets = fileIds.empty() ? m_order : fileIds;
    bool changed = false;
    for (size_t index = 0; index < targets.size(); ++index)
    {
        BatchPrinterFileEntry& entry = m_files.find(targets[index])->second;
        if (entry.m_options.m_copies != options.m_copies ||
            entry.m_options.m_orientation != options.m_orientation)
        {
            entry.m_options = options;
            changed = true;
        }
    }
    if (changed)
    {
        ++m_revision;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::sort(BatchPrinterSortMode mode)
{
    const BatchPrinterResult editable = canEdit();
    if (editable != BatchPrinterSuccess)
    {
        return editable;
    }
    if (mode < BatchPrinterSortName || mode > BatchPrinterSortModified)
    {
        return BatchPrinterInvalidArgument;
    }
    std::vector<uint64_t> order(m_order);
    /** 比较两个有效稳定ID；类型/时间相同时使用文件名和完整路径确定顺序
    @param [in] leftId 左条目身份
    @param [in] rightId 右条目身份
    @return 左项应排在前面返回true
    */
    std::sort(order.begin(), order.end(), [this, mode](uint64_t leftId, uint64_t rightId)
    {
        const BatchPrinterFileInfo& left = m_files.find(leftId)->second.m_info;
        const BatchPrinterFileInfo& right = m_files.find(rightId)->second.m_info;
        if (mode == BatchPrinterSortType && left.m_extension != right.m_extension)
        {
            return left.m_extension < right.m_extension;
        }
        if (mode == BatchPrinterSortModified && left.m_modifiedTimeMs != right.m_modifiedTimeMs)
        {
            return left.m_modifiedTimeMs < right.m_modifiedTimeMs;
        }
        if (left.m_name != right.m_name)
        {
            return left.m_name < right.m_name;
        }
        return left.m_pathKey < right.m_pathKey;
    });
    if (m_order != order)
    {
        m_order.swap(order);
        ++m_revision;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::snapshot(std::vector<BatchPrinterFileEntry>* files,
    uint64_t* revision) const
{
    if (!m_initialized)
    {
        return BatchPrinterNotInitialized;
    }
    if (files == nullptr || revision == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    std::vector<BatchPrinterFileEntry> copy;
    copy.reserve(m_order.size());
    for (size_t index = 0; index < m_order.size(); ++index)
    {
        copy.push_back(m_files.find(m_order[index])->second);
    }
    files->swap(copy);
    *revision = m_revision;
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::getFile(uint64_t fileId, BatchPrinterFileEntry* entry) const
{
    if (!m_initialized)
    {
        return BatchPrinterNotInitialized;
    }
    if (entry == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    const std::map<uint64_t, BatchPrinterFileEntry>::const_iterator found = m_files.find(fileId);
    if (found == m_files.end())
    {
        return BatchPrinterNotFound;
    }
    *entry = found->second;
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::beginBatch(const BatchPrinterPrintSettings& settings,
    BatchPrinterBatchSnapshot* batch)
{
    const BatchPrinterResult editable = canEdit();
    if (editable != BatchPrinterSuccess)
    {
        return editable;
    }
    if (batch == nullptr || !settings.isValid())
    {
        return BatchPrinterInvalidArgument;
    }
    if (m_nextBatchId == (std::numeric_limits<uint64_t>::max)())
    {
        return BatchPrinterLimitExceeded;
    }
    BatchPrinterBatchSnapshot copy;
    copy.m_batchId = m_nextBatchId;
    copy.m_settings = settings;
    std::vector<uint64_t> batchFiles;
    for (size_t index = 0; index < m_order.size(); ++index)
    {
        const BatchPrinterFileEntry& entry = m_files.find(m_order[index])->second;
        if (entry.m_checked)
        {
            copy.m_files.push_back(entry);
            batchFiles.push_back(entry.m_fileId);
        }
    }
    if (copy.m_files.empty())
    {
        return BatchPrinterInvalidArgument;
    }
    // 先完成调用方快照分配，之后状态提交部分不再分配内存
    *batch = copy;
    m_batchFiles.swap(batchFiles);
    m_activeBatchId = m_nextBatchId++;
    for (size_t index = 0; index < m_batchFiles.size(); ++index)
    {
        BatchPrinterFileEntry& entry = m_files.find(m_batchFiles[index])->second;
        entry.m_status = BatchPrinterFileQueued;
        entry.m_result = BatchPrinterSuccess;
        entry.m_detail.clear();
    }
    ++m_revision;
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::updateBatchFile(uint64_t batchId, uint64_t fileId,
    BatchPrinterFileStatus status, BatchPrinterResult result, const std::string& detail)
{
    if (!m_initialized)
    {
        return BatchPrinterNotInitialized;
    }
    if (batchId == 0 || batchId != m_activeBatchId ||
        std::find(m_batchFiles.begin(), m_batchFiles.end(), fileId) == m_batchFiles.end())
    {
        return BatchPrinterInvalidState;
    }
    BatchPrinterFileEntry& entry = m_files.find(fileId)->second;
    if (entry.m_status != BatchPrinterFileQueued && entry.m_status != BatchPrinterFileProcessing)
    {
        return BatchPrinterInvalidState;
    }
    if (status < BatchPrinterFileProcessing || status > BatchPrinterFileSubmissionUnknown ||
        (status == BatchPrinterFileProcessing && entry.m_status != BatchPrinterFileQueued) ||
        ((status == BatchPrinterFileProcessing || status == BatchPrinterFileSubmitted) && result != BatchPrinterSuccess) ||
        (status == BatchPrinterFileCanceled && result != BatchPrinterCanceled) ||
        (status == BatchPrinterFileSubmissionUnknown && result != BatchPrinterSubmissionUnknown) ||
        (status == BatchPrinterFileFailed && (result == BatchPrinterSuccess || result == BatchPrinterCanceled ||
            result == BatchPrinterSubmissionUnknown)))
    {
        return BatchPrinterInvalidArgument;
    }
    entry.m_detail = detail;
    entry.m_status = status;
    entry.m_result = result;
    ++m_revision;
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCatalog::finishBatch(uint64_t batchId)
{
    if (!m_initialized)
    {
        return BatchPrinterNotInitialized;
    }
    if (batchId == 0 || batchId != m_activeBatchId)
    {
        return BatchPrinterInvalidState;
    }
    for (size_t index = 0; index < m_batchFiles.size(); ++index)
    {
        if (m_files.find(m_batchFiles[index])->second.m_status == BatchPrinterFileProcessing)
        {
            return BatchPrinterBusy;
        }
    }
    for (size_t index = 0; index < m_batchFiles.size(); ++index)
    {
        BatchPrinterFileEntry& entry = m_files.find(m_batchFiles[index])->second;
        if (entry.m_status == BatchPrinterFileQueued)
        {
            entry.m_status = BatchPrinterFileCanceled;
            entry.m_result = BatchPrinterCanceled;
            entry.m_detail.clear();
        }
    }
    m_batchFiles.clear();
    m_activeBatchId = 0;
    ++m_revision;
    return BatchPrinterSuccess;
}