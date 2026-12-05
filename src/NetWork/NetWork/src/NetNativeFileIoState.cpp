#ifndef __EMSCRIPTEN__
#include "NetNativeFileIoState.h"
#include "NetWorkWorker.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstring>
#include <algorithm>
#include <cerrno>

#ifdef _WIN32
// Windows拒绝写入只读文件的错误码
static const uint32_t kNetFileIoReadOnlyError = ERROR_ACCESS_DENIED;
// 未提供可用的本地文件名或文件号与源路径不符。
static const uint32_t kNetFileIoPathError = ERROR_INVALID_NAME;
#else
// POSIX拒绝写入只读文件的错误码
static const uint32_t kNetFileIoReadOnlyError = EACCES;
// 本地路径参数不合法时使用 POSIX 参数错误。
static const uint32_t kNetFileIoPathError = EINVAL;
#endif

void NetFileIoState::hash(NetFileIoEntry& entry, NetFileIoHandle& file)
{
    uint64_t length = 0;
    if (!file.size(&length))
    {
        entry.m_result.result = NI_INVALID_STATE;
        entry.m_result.detail = file.lastError();
        return;
    }
    if (entry.m_request.offset > length)
    {
        entry.m_result.result = NI_INVALID_ARGUMENT;
        return;
    }
    if (entry.m_request.offset != 0)
    {
        length = entry.m_request.offset;
    }
    NetInterfaceHashHandle hash = nullptr;
    entry.m_result.result = NetInterface::hashCreate(&hash);
    if (entry.m_result.result != NI_OK)
    {
        return;
    }
    std::vector<uint8_t> bytes;
    try
    {
        bytes.resize(m_hashChunkBytes);
        uint64_t offset = 0;
        while (offset < length && entry.m_result.result == NI_OK)
        {
            if (m_stop.load() || entry.m_cancelled.load())
            {
                entry.m_result.result = NI_CANCELLED;
                break;
            }
            const uint32_t size = static_cast<uint32_t>((std::min)(static_cast<uint64_t>(m_hashChunkBytes), length - offset));
            uint32_t read = 0;
            if (!file.read(offset, bytes.data(), size, &read) || read != size)
            {
                entry.m_result.result = NI_INVALID_STATE;
                entry.m_result.detail = file.lastError();
                break;
            }
            entry.m_result.result = NetInterface::hashUpdate(hash, bytes.data(), read);
            offset += read;
        }
        if (entry.m_result.result == NI_OK)
        {
            entry.m_result.result = NetInterface::hashFinish(hash, entry.m_output.data(), 32);
            if (entry.m_result.result == NI_OK)
            {
                entry.m_outputSize = 32;
                entry.m_result.length = length;
            }
        }
        NetInterface::wipe(bytes.data(), static_cast<uint32_t>(bytes.size()));
    }
    catch (...)
    {
        NetInterface::wipe(bytes.empty() ? nullptr : bytes.data(), static_cast<uint32_t>(bytes.size()));
        entry.m_result.result = NI_NO_MEMORY;
    }
    NetInterface::hashDestroy(hash);
}

void NetFileIoState::execute(NetFileIoEntry& entry)
{
    const auto& request = entry.m_request;
    if (request.operation <= NET_FILE_IO_DUPLICATE_READ || request.operation == NET_FILE_IO_OPEN_TEMPORARY)
    {
        if (m_lastFile == UINT64_MAX)
        {
            entry.m_result.result = NI_LIMIT_EXCEEDED;
            return;
        }
        NetObjectReference<NetFileIoHandle> file;
        entry.m_result.result = m_filePool.create(file);
        if (entry.m_result.result != NI_OK)
        {
            return;
        }
        // 先完成表节点分配。唯一文件执行者尚未发布新编号，异常或打开失败均可直接撤销登记。
        const uint64_t id = m_lastFile + 1;
        const auto slot = m_files.insert(std::make_pair(id, std::move(file))).first;
        /** 打开失败或异常时撤销捕获的文件表槽，由槽内租约回收句柄对象
        @param [in] 未命名指针 作用域拥有者传入的借用地址；回收按捕获槽定位，不使用此值
        @return 无返回值，不单独 delete 借用地址
        */
        const auto eraseSlot = [&](NetFileIoHandle*) { m_files.erase(slot); };
        std::unique_ptr<NetFileIoHandle, decltype(eraseSlot)> opened(slot->second.get(), eraseSlot);
        if (request.operation == NET_FILE_IO_DUPLICATE_READ)
        {
            if (request.descriptor == -1)
            {
                entry.m_result.result = NI_INVALID_STATE;
                return;
            }
            opened->adoptReadHandle(entry.m_request.descriptor);
        }
        else if (!(request.operation == NET_FILE_IO_OPEN_TEMPORARY ? opened->openTemporary(entry.m_path.c_str()) :
            opened->open(entry.m_path.c_str(), request.operation)))
        {
            entry.m_result.result = NI_INVALID_STATE;
            entry.m_result.detail = opened->lastError();
            return;
        }
        // 独占创建直接得到空文件，成功后只发布编号；既有文件和借入的副本仍查询实际长度。
        uint64_t size = 0;
        if (request.operation != NET_FILE_IO_OPEN_NEW && request.operation != NET_FILE_IO_OPEN_TEMPORARY && !opened->size(&size))
        {
            entry.m_result.result = NI_INVALID_STATE;
            entry.m_result.detail = opened->lastError();
            return;
        }
        opened.release();
        m_lastFile = id;
        entry.m_result.file = id;
        entry.m_result.length = size;
        return;
    }
    if (request.operation == NET_FILE_IO_PUBLISH)
    {
        if (m_stop.load() || entry.m_cancelled.load())
        {
            entry.m_result.result = NI_CANCELLED;
            return;
        }
        if (request.file != 0)
        {
            const auto temporary = m_files.find(request.file);
            if (temporary == m_files.end())
            {
                entry.m_result.result = NI_NOT_FOUND;
                return;
            }
            const bool published = temporary->second->publish(entry.m_path.c_str(), entry.m_destination.c_str(), request.flags != 0);
            entry.m_result.result = published ? NI_OK : NI_INVALID_STATE;
            entry.m_result.detail = published ? 0 : temporary->second->lastError();
        }
        else
        {
            entry.m_result.result = CSystem::publishFileUtf8(entry.m_path.c_str(), entry.m_destination.c_str(),
                request.flags != 0, &entry.m_result.detail) ? NI_OK : NI_INVALID_STATE;
        }
        return;
    }
    const auto found = m_files.find(request.file);
    if (found == m_files.end())
    {
        entry.m_result.result = NI_NOT_FOUND;
        return;
    }
    NetFileIoHandle& file = *found->second;
    bool result = false;
    if (request.operation == NET_FILE_IO_READ)
    {
        uint32_t received = 0;
        result = file.read(request.offset, request.size ? entry.m_output.data() : nullptr, request.size, &received);
        entry.m_outputSize = result ? received : 0;
        entry.m_result.length = received;
    }
    else if (request.operation == NET_FILE_IO_WRITE)
    {
        result = file.write(request.offset, entry.m_inputSize == 0 ? nullptr : entry.m_input.data(), request.size);
        if (result && request.flags != 0)
        {
            result = file.flush();
        }
        entry.m_result.length = result ? request.size : 0;
    }
    else if (request.operation == NET_FILE_IO_SIZE)
    {
        result = file.size(&entry.m_result.length);
    }
    else if (request.operation == NET_FILE_IO_RESIZE)
    {
        result = file.resize(request.offset);
    }
    else if (request.operation == NET_FILE_IO_FLUSH)
    {
        result = file.flush();
    }
    else if (request.operation == NET_FILE_IO_HASH)
    {
        hash(entry, file);
        return;
    }
    else if (request.operation == NET_FILE_IO_CLOSE)
    {
        result = file.close();
    }
    entry.m_result.result = result ? NI_OK : NI_INVALID_STATE;
    entry.m_result.detail = result ? 0 : file.lastError();
}

NetFileIoHandle::NetFileIoHandle() :
m_handle(-1),
m_error(0),
m_writable(false),
m_ownsTemporary(false)
{

}

NetFileIoHandle::~NetFileIoHandle()
{
    close();
}

bool NetFileIoHandle::open(const char* path, uint32_t mode)
{
    if (m_handle != -1)
    {
        return false;
    }
    // 新建或恢复的可写文件记录精确源路径，以便PUBLISH携带file核对来源；普通CLOSE仍不删除它。
    // 自动删除权仍只由openTemporary在独占创建成功后授予。
    if (mode == NET_FILE_IO_OPEN_NEW || mode == NET_FILE_IO_OPEN_WRITE)
    {
        m_temporary = CSystem::resolveFilePathUtf8(path, false, &m_error);
        if (m_temporary.empty())
        {
            return false;
        }
    }
    m_handle = CSystem::openFileHandle((mode == NET_FILE_IO_OPEN_NEW || mode == NET_FILE_IO_OPEN_WRITE) ? m_temporary.c_str() : path, mode, &m_error);
    m_writable = m_handle != -1 && mode != 1;
    return m_handle != -1;
}

bool NetFileIoHandle::openTemporary(const char* path)
{
    if (m_handle != -1 || path == nullptr)
    {
        return false;
    }
    m_temporary = CSystem::resolveFilePathUtf8(path, true, &m_error);
    if (m_temporary.empty())
    {
        return false;
    }
#ifdef _WIN32
    // 必须在创建文件前完成可失败的转换；取得删除责任后，关闭路径不再分配。
    m_cleanupPath = CStringManager::Utf8ToUnicode(m_temporary);
    if (m_cleanupPath.empty())
    {
        m_error = ERROR_NO_UNICODE_TRANSLATION;
        return false;
    }
#endif
    m_handle = CSystem::openFileHandle(m_temporary.c_str(), NET_FILE_IO_OPEN_NEW, &m_error);
    if (m_handle == -1)
    {
        return false;
    }
    m_writable = true;
    m_ownsTemporary = true;
    return true;
}

bool NetFileIoHandle::publish(const char* source, const char* destination, bool replace)
{
    m_error = 0;
    if (!m_writable)
    {
        m_error = kNetFileIoReadOnlyError;
        return false;
    }
    if (m_handle == -1 || m_temporary.empty() || source == nullptr || destination == nullptr)
    {
        m_error = kNetFileIoPathError;
        return false;
    }
    const std::string from = CSystem::resolveFilePathUtf8(source, false, &m_error);
    if (from.empty())
    {
        return false;
    }
    if (from != m_temporary)
    {
#ifdef _WIN32
        // 大小写不敏感目录可用同一名称的不同拼写；敏感目录中的两个文件必须区分。
        const std::string existing = CSystem::canonicalPathUtf8(source, true, true);
        if (existing.empty() || existing != CSystem::canonicalPathUtf8(m_temporary, true, true))
        {
            m_error = kNetFileIoPathError;
            return false;
        }
#else
        m_error = kNetFileIoPathError;
        return false;
#endif
    }
    const std::string to = CSystem::resolveFilePathUtf8(destination, false, &m_error);
    if (to.empty())
    {
        return false;
    }
    if (!CSystem::closeFileHandle(&m_handle, &m_error) ||
        !CSystem::publishFileUtf8(m_temporary.c_str(), to.c_str(), replace, &m_error))
    {
        return false;
    }
    m_ownsTemporary = false;
    m_temporary.clear();
#ifdef _WIN32
    m_cleanupPath.clear();
#endif
    return true;
}

void NetFileIoHandle::adoptReadHandle(intptr_t& native)
{
    m_handle = native;
    native = -1;
}

bool NetFileIoHandle::read(uint64_t offset, uint8_t* bytes, uint32_t size, uint32_t* received)
{
    return CSystem::readFileHandle(m_handle, offset, bytes, size, received, &m_error);
}

bool NetFileIoHandle::write(uint64_t offset, const uint8_t* bytes, uint32_t size)
{
    if (!m_writable)
    {
        m_error = kNetFileIoReadOnlyError;
        return false;
    }
    return CSystem::writeFileHandle(m_handle, offset, bytes, size, &m_error);
}

bool NetFileIoHandle::flush()
{
    if (!m_writable)
    {
        m_error = kNetFileIoReadOnlyError;
        return false;
    }
    return CSystem::flushFileHandle(m_handle, &m_error);
}

bool NetFileIoHandle::size(uint64_t* bytes)
{
    return CSystem::fileHandleSize(m_handle, bytes, &m_error);
}

bool NetFileIoHandle::resize(uint64_t bytes)
{
    if (!m_writable)
    {
        m_error = kNetFileIoReadOnlyError;
        return false;
    }
    return CSystem::resizeFileHandle(m_handle, bytes, &m_error);
}

bool NetFileIoHandle::close()
{
    m_writable = false;
    const bool closed = CSystem::closeFileHandle(&m_handle, &m_error);
    bool removed = true;
    if (m_ownsTemporary)
    {
#ifdef _WIN32
        removed = CSystem::deleteFile(m_cleanupPath, closed ? &m_error : nullptr);
#else
        // POSIX路径原本就是UTF8字节，避免经过宽字符再次分配并转换。
        removed = CSystem::deleteFile(m_temporary.c_str(), closed ? &m_error : nullptr);
#endif
        if (removed)
        {
            m_ownsTemporary = false;
            m_temporary.clear();
#ifdef _WIN32
            m_cleanupPath.clear();
#endif
        }
    }
    return closed && removed;
}

uint32_t NetFileIoHandle::lastError() const
{
    return m_error;
}

NetFileIoEntry::NetFileIoEntry(const NetFileIoRequest& request) :
m_request(request),
m_inputSize(0),
m_outputSize(0),
m_cancelled(false),
m_completed(false)
{
    std::memset(&m_result, 0, sizeof(m_result));
    m_result.id = request.id;
    m_result.operation = request.operation;
    m_result.file = request.file;
    m_result.offset = request.offset;
    m_result.result = NI_OK;
    if (request.path != nullptr)
    {
        m_path = request.path;
    }
    if (request.destination != nullptr)
    {
        m_destination = request.destination;
    }
    m_request.path = nullptr;
    m_request.destination = nullptr;
    m_request.bytes = nullptr;
    // 最后取得副本，确保此前复制路径抛异常时没有待释放的系统资源。
    m_request.descriptor = request.operation == NET_FILE_IO_DUPLICATE_READ ?
        CSystem::duplicateFileHandle(request.descriptor, &m_result.detail) : -1;
}

NetFileIoEntry::~NetFileIoEntry()
{
    if (m_request.descriptor != -1)
    {
        CSystem::closeFileHandle(&m_request.descriptor);
    }
    NetInterface::wipe(m_input.data(), m_inputSize);
    NetInterface::wipe(m_output.data(), m_output.capacity());
}

std::atomic<size_t> NetFileIoState::m_instances(0);

NetFileIoState::NetFileIoState(const NetWorkFilePools& pools) :
m_wake(pools.m_wake),
m_idleWaitMs(pools.m_idleWaitMs),
m_maintenanceBudget(pools.m_maintenanceBudget),
m_hashChunkBytes(pools.m_hashChunkBytes),
m_notified(false),
m_admission(0),
m_poolStatus(NI_OK),
m_queued(false),
m_bodies(pools.m_bodies),
m_entryPool(pools.m_entries),
m_filePool(pools.m_files),
m_stop(false),
m_done(false),
m_waitFailed(false),
m_lastRequest(0),
m_allocatedRequest(0),
m_lastFile(0)
{
    m_poolStatus = m_entryPool.status();
    if (m_poolStatus == NI_OK)
    {
        m_poolStatus = m_filePool.status();
    }
    if (m_poolStatus == NI_OK)
    {
        m_poolStatus = m_bodies.status();
    }
    const LockFreeQueueResult configured = pools.m_queue.apply(m_queued);
    const LockFreeQueueResult initialized = configured == LockFreeQueueSuccess ? m_queued.tryInit() : configured;
    if (m_poolStatus == NI_OK)
    {
        m_poolStatus = NetResourceStatus::queue(initialized);
    }
    if (!m_idleWaitMs || m_idleWaitMs > INT32_MAX || !m_maintenanceBudget || m_hashChunkBytes == 0 || m_hashChunkBytes > 65536)
    {
        m_poolStatus = NI_INVALID_ARGUMENT;
    }
    if (m_poolStatus == NI_OK)
    {
        m_poolStatus = NetWorkWakeStatus(m_wake.initializationResult().status);
    }
    m_instances.fetch_add(1);
}

NetFileIoState::~NetFileIoState()
{
    m_instances.fetch_sub(1);
}

void NetFileIoState::stop()
{
    m_admission.fetch_or(2);
    m_stop.store(true);
    wake();
}

void NetFileIoState::wake()
{
    if (!m_notified.exchange(true))
    {
        // 竞争在信号量内重试，容量不等待；合并标志保证最多保留一个唤醒提示。
        m_wake.trySignal(true, false);
    }
}

NetFileIoAdmission::NetFileIoAdmission(NetFileIoState& state) :
m_state(state),
m_accepted(false)
{
    uint32_t expected = 0;
    m_accepted = m_state.m_admission.compare_exchange_strong(expected, 1);
}

NetFileIoAdmission::~NetFileIoAdmission()
{
    if (m_accepted)
    {
        m_state.m_admission.fetch_sub(1);
        m_state.wake();
    }
}

bool NetFileIoAdmission::accepted() const
{
    return m_accepted;
}

NetFileIoTask::NetFileIoTask(const std::shared_ptr<NetFileIoState>& state) :
m_state(state)
{

}

void NetFileIoTask::stopTask()
{
    m_state->stop();
}

void NetFileIoTask::doTask()
{
    for (;;)
    {
        NetFileIoEntry* entry = nullptr;
        if (!m_state->m_queued.pop(&entry))
        {
            // 先清合并标志并消费旧提示，再观察队列；若新发布被提前消费也能从队列看到。
            m_state->m_notified.store(false);
            while (m_state->m_wake.waitResult(0).committed)
            {
            }
            const bool closed = m_state->m_admission.load() == 2;
            if (!m_state->m_queued.pop(&entry))
            {
                if (closed)
                {
                    break;
                }
                const SemaphoreResult waited = m_state->m_wake.waitResult(m_state->m_idleWaitMs);
                if (waited.status != SEMAPHORE_OK && waited.status != SEMAPHORE_TIMEOUT)
                {
                    m_state->m_waitFailed = true;
                    m_state->stop();
                    CSystem::Sleep(1);
                }
                m_state->m_queued.maintain(m_state->m_maintenanceBudget);
                continue;
            }
        }
        try
        {
            if (m_state->m_stop.load() || entry->m_cancelled.load())
            {
                entry->m_result.result = m_state->m_waitFailed ? NI_INVALID_STATE : NI_CANCELLED;
            }
            else
            {
                m_state->execute(*entry);
            }
        }
        catch (...)
        {
            entry->m_result.result = NI_NO_MEMORY;
        }
        // CLOSE／PUBLISH的完成结果消耗file所有权，即使排队时已取消或执行异常也必须回收。
        // 文件表仅本执行者访问，释放句柄及临时文件时不持协调锁。
        if (entry->m_request.operation == NET_FILE_IO_CLOSE || entry->m_request.operation == NET_FILE_IO_PUBLISH)
        {
            m_state->m_files.erase(entry->m_request.file);
        }
        // 此release为工作线程最后一次访问entry，owner取得完成后即可consume并释放。
        entry->m_completed.store(true, std::memory_order_release);
    }
    m_state->m_files.clear();
    m_state->m_done.store(true);
}
#endif