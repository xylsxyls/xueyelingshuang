#pragma once

#include <stdint.h>
#include <map>
#include "CookStateOwner.h"
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include <string>

struct VideoUploadInfo
{
	std::string m_uploadId;
	int64_t m_expectedBytes;
	int64_t m_receivedBytes;
	std::string m_mediaType;
};

/** Receives authenticated video uploads in bounded, ordered chunks. */
class CookVideoUploadService
{
public:
	CookVideoUploadService();
    bool startWorker() { return m_owner.start(); }

	bool start(const std::string& userId,
	           const std::string& mediaType,
	           const std::string& fileName,
	           int64_t expectedBytes,
	           int64_t maxBytes,
	           VideoUploadInfo& upload,
	           std::string& message);

	bool append(const std::string& userId,
	            const std::string& uploadId,
	            int64_t offset,
	            const std::string& chunk,
	            int64_t& receivedBytes,
	            std::string& message);

	bool finish(const std::string& userId,
	            const std::string& uploadId,
	            std::string& relativeFilePath,
	            int32_t& fileSizeBytes,
	            std::string& mediaType,
	            std::string& message);

	bool cancel(const std::string& userId, const std::string& uploadId);

    /** 为认证网关流保留上传文件，调用方在业务执行者上运行
    @param [in] userId 已认证用户
    @param [in] uploadId start返回的标识
    @param [in] total 匹配已保留总长
    @param [out] path 只供本机文件执行者
    @return 保留成功
    */
    bool reserveGatewayFile(const std::string& userId, const std::string& uploadId, uint64_t total, std::string& path);

    /** 关闭文件后尝试更新收件状态，不进行I/O或等待锁；成功后才允许最终ACK
    @param [in] userId 保留时核验的用户
    @param [in] uploadId 标识
    @param [in] total 核验字节数
    @param [in] success 摘要和关闭成功
    @return NI_OK、NEED_MORE背压或负数
    */
    int32_t tryEndGatewayFile(const std::string& userId, const std::string& uploadId, uint64_t total, bool success);

	static void removeFile(const std::string& relativeFilePath);

private:
	enum TransferState { Writing, CancelRequested, Succeeded, Failed };
    struct Transfer
    {
        Transfer(const std::string& uid, uint64_t size) : user(uid), bytes(size), state(Writing) {}
        const std::string user;
        const uint64_t bytes;
        std::atomic<int> state;
    };
    struct Session
	{
        /** 初始化新旧入口共用状态 */
        Session();
		std::string m_userId;
		std::string m_tempPath;
		std::string m_relativeFilePath;
		std::string m_mediaType;
		int64_t m_expectedBytes;
		int64_t m_receivedBytes;
		int64_t m_createdAtSeconds;
        bool m_gatewayWriting;
        std::shared_ptr<Transfer> m_transfer;
        bool m_cancelRequested;
	};

	void pruneExpiredNoLock(int64_t nowSeconds);
	void removeStalePartsNoLock(const std::string& root);
	std::map<std::string, Session> m_sessions;
	CookTaskOwner m_owner;
    LockFreeHashMap<std::string, std::shared_ptr<Transfer>> m_transfers;
	bool m_stagingScanned;
};