#include "BatchPrinterRuntime.h"
#include "BatchPrinterTask.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <chrono>
#include "CSystem/CSystemAPI.h"
#include <limits>
#include <string.h>

BatchPrinterRuntime::BatchPrinterRuntime() :
m_initialized(false),
m_closing(false),
m_nextId(1),
m_logicId(0),
m_shutdownId(0),
m_callback(nullptr),
m_userData(nullptr)
{

}

BatchPrinterRuntime::~BatchPrinterRuntime()
{
    uninit();
}

BatchPrinterResult BatchPrinterRuntime::init(const BpcConfig& config,
    BpcEventCallback callback, void* userData)
{
    if (m_initialized)
    {
        return BatchPrinterInvalidState;
    }
    if (config.size != sizeof(BpcConfig) || callback == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    BatchPrinterCoreConfig copy;
    copy.m_maxFiles = config.maxFiles;
    copy.m_maxScanEntries = config.maxScanEntries;
    copy.m_maxPagePixels = config.maxPagePixels;
    if (!copy.isValid())
    {
        return BatchPrinterInvalidArgument;
    }
    m_config = copy;
    m_callback = callback;
    m_userData = userData;
    m_catalog.init(copy);
    try
    {
        m_logicId = CTaskThreadManager::instance().init();
        m_shutdownId = CTaskThreadManager::instance().init();
        if (m_logicId == 0 || m_shutdownId == 0)
        {
            throw std::bad_alloc();
        }
        m_initialized = true;
        LOGINFO("BatchPrinter init worker=%u cleanup=%u", m_logicId, m_shutdownId);
        return BatchPrinterSuccess;
    }
    catch (...)
    {
        CTaskThreadManager::instance().uninit(m_logicId);
        CTaskThreadManager::instance().uninit(m_shutdownId);
        m_logicId = m_shutdownId = 0;
        m_catalog.uninit();
        m_callback = nullptr;
        m_userData = nullptr;
        return BatchPrinterInternalError;
    }
}

bool BatchPrinterRuntime::post(uint32_t threadId, const std::shared_ptr<BatchPrinterWork>& work,
    BatchPrinterTaskStage stage)
{
    const std::shared_ptr<CTaskThread> thread = CTaskThreadManager::instance().getThreadInterface(threadId);
    if (!thread)
    {
        return false;
    }
    std::shared_ptr<CTask> task(new BatchPrinterTask(this, work, stage));
    return thread->postTaskResult(task, 1).m_committed;
}

BatchPrinterResult BatchPrinterRuntime::submit(const BpcCommand& command, uint64_t* requestId)
{
    if (requestId == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    *requestId = 0;
    if (!m_initialized || m_closing)
    {
        return BatchPrinterNotInitialized;
    }
    if (command.size != sizeof(BpcCommand) || command.type < BpcImportFiles || command.type > BpcSnapshot ||
        command.pathCount > m_config.m_maxFiles || command.fileIdCount > m_config.m_maxFiles ||
        (command.pathCount != 0 && command.paths == nullptr) ||
        (command.fileIdCount != 0 && command.fileIds == nullptr) || command.flag < 0 || command.flag > 1 ||
        command.color < 0 || command.color > 1 || command.dpi == 0 || command.dpi > 600)
    {
        return BatchPrinterInvalidArgument;
    }
    uint64_t id = m_nextId.load();
    do
    {
        if (id == (std::numeric_limits<uint64_t>::max)())
        {
            return BatchPrinterLimitExceeded;
        }
    } while (!m_nextId.compare_exchange_weak(id, id + 1));
    std::shared_ptr<BatchPrinterWork> work(new BatchPrinterWork());
    work->m_id = id;
    work->m_command = command;
    work->m_command.paths = nullptr;
    work->m_command.fileIds = nullptr;
    work->m_command.directory = nullptr;
    work->m_command.printer = nullptr;
    for (uint32_t index = 0; index < command.pathCount; ++index)
    {
        if (command.paths[index] == nullptr)
        {
            return BatchPrinterInvalidArgument;
        }
        work->m_paths.push_back(command.paths[index]);
    }
    if (command.fileIdCount != 0)
    {
        work->m_fileIds.assign(command.fileIds, command.fileIds + command.fileIdCount);
    }
    if (command.directory != nullptr)
    {
        work->m_directory = command.directory;
    }
    if (command.printer != nullptr)
    {
        work->m_printer = command.printer;
    }
    const LockFreeMapStatus inserted = m_active.tryInsert(0, work, true);
    if (inserted != LOCK_FREE_MAP_COMMITTED)
    {
        return inserted == LOCK_FREE_MAP_EXISTS ? BatchPrinterBusy : BatchPrinterInternalError;
    }
    if (m_closing.load())
    {
        m_active.tryErase(0, true);
        return BatchPrinterNotInitialized;
    }
    try
    {
        if (!post(m_logicId, work, BatchPrinterDispatchStage))
        {
            m_active.tryErase(0, true);
            return BatchPrinterInternalError;
        }
    }
    catch (...)
    {
        m_active.tryErase(0, true);
        throw;
    }
    *requestId = work->m_id;
    LOGINFO("BatchPrinter accepted request=%llu command=%d", work->m_id, command.type);
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterRuntime::cancel(uint64_t requestId)
{
    if (!m_initialized)
    {
        return BatchPrinterNotInitialized;
    }
    std::shared_ptr<BatchPrinterWork> active;
    if (!m_active.get(0, active) || active->m_id != requestId)
    {
        return BatchPrinterNotFound;
    }
    active->m_exit.store(true);
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterRuntime::requestShutdown()
{
    if (!m_initialized || m_closing.exchange(true))
    {
        return BatchPrinterSuccess;
    }
    std::shared_ptr<BatchPrinterWork> active;
    if (m_active.get(0, active))
    {
        active->m_exit.store(true);
    }
    try
    {
        if (post(m_shutdownId, std::shared_ptr<BatchPrinterWork>(), BatchPrinterShutdownStage))
        {
            return BatchPrinterSuccess;
        }
    }
    catch (...)
    {
        m_closing = false;
        throw;
    }
    m_closing = false;
    return BatchPrinterInternalError;
}

void BatchPrinterRuntime::uninit()
{
    if (!m_initialized)
    {
        return;
    }
    bool submitted = false;
    try
    {
        submitted = requestShutdown() == BatchPrinterSuccess;
    }
    catch (...)
    {
        submitted = false;
    }
    if (!submitted)
    {
        // 仅宿主退出阶段走兜底路径，仍然先等待在途IO，不能释放活跃回调目标
        shutdown();
    }
    CTaskThreadManager::instance().waitForEnd(m_shutdownId);
    m_shutdownId = 0;
    m_catalog.uninit();
    m_callback = nullptr;
    m_userData = nullptr;
    m_initialized = false;
    m_closing = false;
}

void BatchPrinterRuntime::run(const std::shared_ptr<BatchPrinterWork>& work, BatchPrinterTaskStage stage)
{
    if (stage == BatchPrinterShutdownStage)
    {
        shutdown();
        return;
    }
    try
    {
        if (m_closing.load()) work->m_exit.store(true);
        dispatch(work);
    }
    catch (...)
    {
        work->m_result = BatchPrinterInternalError;
    }
    try
    {
        complete(work);
    }
    catch (...)
    {
        work->m_result = BatchPrinterInternalError;
        work->m_devices.clear();
        work->m_detail.clear();
        notify(work, BpcCompleted, false, 0, 0);
    }
}

void BatchPrinterRuntime::dispatch(const std::shared_ptr<BatchPrinterWork>& work)
{
    if (work->m_exit.load())
    {
        work->m_result = BatchPrinterCanceled;
        return;
    }
    const int32_t type = work->m_command.type;
    BatchPrinterFileOptions options;
    options.m_copies = work->m_command.copies;
    options.m_orientation = static_cast<BatchPrinterOrientation>(work->m_command.orientation);
    if ((type == BpcImportFiles || type == BpcScanDirectory || type == BpcApplyOptions) && !options.isValid())
    {
        work->m_result = BatchPrinterInvalidArgument;
    }
    else if (type == BpcSetChecked)
    {
        work->m_result = m_catalog.setChecked(work->m_fileIds, work->m_command.flag != 0);
    }
    else if (type == BpcApplyOptions)
    {
        work->m_result = m_catalog.applyOptions(work->m_fileIds, options);
    }
    else if (type == BpcSort)
    {
        work->m_result = m_catalog.sort(static_cast<BatchPrinterSortMode>(work->m_command.sortMode));
    }
    else if (type == BpcPreview || type == BpcOpenForEditing)
    {
        work->m_result = m_catalog.getFile(work->m_command.fileId, &work->m_file);
    }
    else if (type == BpcPrint)
    {
        BatchPrinterPrintSettings settings;
        settings.m_printerId = work->m_printer;
        settings.m_duplex = static_cast<BatchPrinterDuplex>(work->m_command.duplex);
        settings.m_color = work->m_command.color != 0;
        settings.m_intervalMs = work->m_command.intervalMs;
        work->m_result = m_catalog.beginBatch(settings, &work->m_batch);
    }
    if (work->m_result != BatchPrinterSuccess || type == BpcSetChecked || type == BpcApplyOptions ||
        type == BpcSort || type == BpcSnapshot)
    {
        return;
    }
    execute(work);
}

void BatchPrinterRuntime::execute(const std::shared_ptr<BatchPrinterWork>& work)
{
    if (work->m_exit.load())
    {
        work->m_result = BatchPrinterCanceled;
        return;
    }
    const int32_t type = work->m_command.type;
    if (type == BpcImportFiles)
    {
        work->m_result = BatchPrinterFileSystem::collectFiles(work->m_paths, m_config, work->m_exit, &work->m_scan);
    }
    else if (type == BpcScanDirectory)
    {
        LOGINFO("BatchPrinter scan request=%llu directory=%s recursive=%d", work->m_id,
            work->m_directory.c_str(), work->m_command.flag != 0);
        work->m_result = BatchPrinterFileSystem::scanDirectory(work->m_directory,
            work->m_command.flag != 0, m_config, work->m_exit, &work->m_scan);
    }
    else if (type == BpcRefreshPrinters)
    {
        work->m_result = BatchPrinterBackend::printers(&work->m_devices, &work->m_detail);
        for (const BatchPrinterDevice& device : work->m_devices)
            LOGINFO("BatchPrinter printer=%s default=%d", device.m_id.c_str(), device.m_default);
    }
    else if (type == BpcPreview)
    {
        const BatchPrinterPageSpec paper = BatchPrinterBackend::paperForPrinter(work->m_printer,
            work->m_file.m_options.m_orientation, nullptr);
        LOGINFO("BatchPrinter preview request=%llu file=%s printer=%s page=%u dpi=%u paper_um=%lldx%lld",
            work->m_id, work->m_file.m_info.m_path.c_str(), work->m_printer.c_str(), work->m_command.pageIndex + 1,
            work->m_command.dpi, paper.m_widthUm, paper.m_heightUm);
        notify(work, BpcProgress, false, 1, 2);
        work->m_result = BatchPrinterBackend::render(work->m_file, work->m_command.pageIndex,
            work->m_command.dpi, work->m_command.color != 0, paper, m_config, work->m_exit, &work->m_page, &work->m_detail);
        if (work->m_exit.load())
        {
            work->m_page.m_pixels.clear();
            work->m_result = BatchPrinterCanceled;
        }
    }
    else if (type == BpcOpenForEditing)
    {
        work->m_result = BatchPrinterBackend::openForEditing(work->m_file.m_info.m_path, &work->m_detail);
    }
    else if (type == BpcPrint)
    {
        const uint32_t total = static_cast<uint32_t>(work->m_batch.m_files.size());
        notify(work, BpcProgress, true, 0, total);
        for (size_t index = 0; index < work->m_batch.m_files.size(); ++index)
        {
            if (work->m_exit.load())
            {
                work->m_result = BatchPrinterCanceled;
                work->m_detail = GetBatchPrinterResultText(BatchPrinterCanceled);
                break;
            }
            BatchPrinterFileEntry& file = work->m_batch.m_files[index];
            file.m_status = BatchPrinterFileProcessing;
            file.m_result = BatchPrinterSuccess;
            work->m_detail = file.m_info.m_name;
            notify(work, BpcProgress, false, static_cast<uint32_t>(index), total, &file);
            LOGINFO("BatchPrinter print request=%llu file=%s printer=%s copies=%u orientation=%d duplex=%d color=%d",
                work->m_id, file.m_info.m_path.c_str(), work->m_printer.c_str(), file.m_options.m_copies,
                file.m_options.m_orientation, work->m_batch.m_settings.m_duplex, work->m_batch.m_settings.m_color);
            std::string detail;
            const BatchPrinterResult result = BatchPrinterBackend::print(file, work->m_batch.m_settings,
                m_config, work->m_exit, &detail);
            file.m_result = result;
            file.m_status = result == BatchPrinterSuccess ? BatchPrinterFileSubmitted :
                result == BatchPrinterCanceled ? BatchPrinterFileCanceled :
                result == BatchPrinterSubmissionUnknown ? BatchPrinterFileSubmissionUnknown : BatchPrinterFileFailed;
            m_catalog.updateBatchFile(work->m_batch.m_batchId, file.m_fileId, file.m_status,
                file.m_result, detail);
            if (result != BatchPrinterSuccess)
            {
                if (result == BatchPrinterCanceled ||
                    result == BatchPrinterSubmissionUnknown ||
                    work->m_result == BatchPrinterSuccess)
                {
                    work->m_result = result;
                }
            }
            work->m_detail = file.m_info.m_name + ": " + GetBatchPrinterResultText(result);
            if (!detail.empty()) work->m_detail += " (" + detail + ")";
            LOGINFO("BatchPrinter job request=%llu fileId=%llu result=%d detail=%s",
                work->m_id, file.m_fileId, result, detail.c_str());
            notify(work, BpcProgress, false, static_cast<uint32_t>(index + 1), total, &file);
            if (index + 1 < work->m_batch.m_files.size())
            {
                // 有界小段等待，不创建新线程，取消最多等待一个50ms间隔
                uint32_t remaining = work->m_batch.m_settings.m_intervalMs;
                while (remaining != 0 && !work->m_exit.load())
                {
                    const uint32_t slice = remaining < 50 ? remaining : 50;
                    CSystem::sleepPrecise(slice);
                    remaining -= slice;
                }
            }
        }
    }
}

void BatchPrinterRuntime::complete(const std::shared_ptr<BatchPrinterWork>& work)
{
    const int32_t type = work->m_command.type;
    if ((type == BpcImportFiles || type == BpcScanDirectory) &&
        (work->m_result == BatchPrinterSuccess || work->m_result == BatchPrinterLimitExceeded))
    {
        if (work->m_exit.load())
        {
            work->m_result = BatchPrinterCanceled;
        }
        else
        {
            BatchPrinterFileOptions options;
            options.m_copies = work->m_command.copies;
            options.m_orientation = static_cast<BatchPrinterOrientation>(work->m_command.orientation);
            std::vector<BatchPrinterImportItem> report;
            const BatchPrinterResult result = m_catalog.append(work->m_scan.m_files, options, &report);
            if (result != BatchPrinterSuccess)
            {
                work->m_result = result;
            }
            uint32_t added = 0;
            uint32_t duplicates = 0;
            uint32_t rejected = static_cast<uint32_t>(work->m_scan.m_rejected.size());
            for (size_t index = 0; index < report.size(); ++index)
            {
                if (report[index].m_result == BatchPrinterSuccess)
                {
                    ++added;
                }
                else if (report[index].m_result == BatchPrinterDuplicate)
                {
                    ++duplicates;
                }
                else
                {
                    ++rejected;
                }
            }
            work->m_detail = CStringManager::UnicodeToUtf8(CStringManager::Format(
                L"新增 %u 项，重复 %u 项，跳过 %u 项", added, duplicates, rejected));
            for (size_t index = 0; index < work->m_scan.m_rejected.size() && index < 8; ++index)
            {
                work->m_detail += "\n" + work->m_scan.m_rejected[index].m_path + ": " +
                    GetBatchPrinterResultText(work->m_scan.m_rejected[index].m_result);
            }
        }
    }
    if (type == BpcPrint && work->m_batch.m_batchId != 0)
    {
        m_catalog.finishBatch(work->m_batch.m_batchId);
    }
    LOGINFO("BatchPrinter completed request=%llu command=%d result=%d detail=%s",
        work->m_id, type, work->m_result, work->m_detail.c_str());
    notify(work, BpcCompleted, true, 0, 0);
}

void BatchPrinterRuntime::notify(const std::shared_ptr<BatchPrinterWork>& work, int32_t type,
    bool includeSnapshot, uint32_t completed, uint32_t total, const BatchPrinterFileEntry* changed)
{
    BpcEvent event;
    memset(&event, 0, sizeof(event));
    event.type = type;
    event.completed = completed;
    event.total = total;
    std::vector<BatchPrinterFileEntry> snapshot;
    std::vector<BpcFile> files;
    std::vector<BpcPrinter> printers;
    if (includeSnapshot)
    {
        m_catalog.snapshot(&snapshot, &event.revision);
    }
    else if (changed != nullptr)
    {
        snapshot.push_back(*changed);
    }
    if (!snapshot.empty())
    {
        files.resize(snapshot.size());
        for (size_t index = 0; index < snapshot.size(); ++index)
        {
            const BatchPrinterFileEntry& entry = snapshot[index];
            BpcFile& row = files[index];
            row.id = entry.m_fileId;
            row.path = entry.m_info.m_path.c_str();
            row.name = entry.m_info.m_name.c_str();
            row.extension = entry.m_info.m_extension.c_str();
            row.sizeBytes = entry.m_info.m_sizeBytes;
            row.checked = entry.m_checked ? 1 : 0;
            row.copies = entry.m_options.m_copies;
            row.orientation = entry.m_options.m_orientation;
            row.status = entry.m_status;
            row.result = entry.m_result;
        }
        event.files = files.empty() ? nullptr : files.data();
        event.fileCount = static_cast<uint32_t>(files.size());
    }
    if (work)
    {
        event.command = work->m_command.type;
        event.requestId = work->m_id;
        event.result = work->m_result;
        event.message = work->m_detail.empty() ? GetBatchPrinterResultText(work->m_result) : work->m_detail.c_str();
        printers.resize(work->m_devices.size());
        for (size_t index = 0; index < work->m_devices.size(); ++index)
        {
            printers[index].id = work->m_devices[index].m_id.c_str();
            printers[index].isDefault = work->m_devices[index].m_default ? 1 : 0;
        }
        event.printers = printers.empty() ? nullptr : printers.data();
        event.printerCount = static_cast<uint32_t>(printers.size());
        if (work->m_result == BatchPrinterSuccess && !work->m_page.m_pixels.empty())
        {
            event.pixels = work->m_page.m_pixels.data();
            event.width = work->m_page.m_width;
            event.height = work->m_page.m_height;
            event.stride = work->m_page.m_stride;
            event.pageCount = work->m_page.m_pageCount;
        }
    }
    if (type == BpcCompleted) m_active.tryErase(0, true);
    try
    {
        if (m_callback != nullptr)
        {
            m_callback(m_userData, &event);
        }
    }
    catch (...)
    {
        LOGERROR("BatchPrinter receiver threw an exception");
    }
}

void BatchPrinterRuntime::shutdown()
{
    CTaskThreadManager::instance().waitForEnd(m_logicId);
    notify(std::shared_ptr<BatchPrinterWork>(), BpcShutdownCompleted, false, 0, 0);
}
