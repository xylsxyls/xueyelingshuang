#include "CookStorageService.h"
#include "Config.h"
#include "CookHelper.h"
#include "CStringManager/CStringManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"
#include <algorithm>
#include <iostream>

namespace
{
const char* const usage = "CookServer --reconcile-redis --cook-config FILE --backup NEW_FILE --report NEW_FILE";
const size_t maxSnapshotBytes = 64 * 1024 * 1024;
typedef std::shared_ptr<HiRedisResultSet> Reply;
typedef rapidjson::Writer<rapidjson::StringBuffer> Writer;

int fail(const char* message)
{
    std::cerr << "Redis recovery: " << message << std::endl;
    return 1;
}

// Reserve both destinations exclusively before changing Redis. Keep only completed outputs.
class RecoveryFile
{
public:
    explicit RecoveryFile(const std::string& path) : m_path(path), m_handle(CSystem::openFileHandle(path.c_str(), 2)),
        m_remove(m_handle != -1) {}
    ~RecoveryFile()
    {
        if (m_remove)
        {
            CSystem::closeFileHandle(&m_handle);
            CSystem::deleteFile(CStringManager::Utf8ToUnicode(m_path));
        }
    }
    bool opened() const { return m_handle != -1; }
    bool finish(const rapidjson::StringBuffer& json)
    {
        if (json.GetSize() > UINT32_MAX || !CSystem::writeFileHandle(m_handle, 0,
            reinterpret_cast<const uint8_t*>(json.GetString()), static_cast<uint32_t>(json.GetSize())) ||
            !CSystem::flushFileHandle(m_handle)) return false;
        if (!CSystem::closeFileHandle(&m_handle)) return false;
        m_remove = false;
        return true;
    }
private:
    RecoveryFile(const RecoveryFile&);
    RecoveryFile& operator=(const RecoveryFile&);
    std::string m_path;
    intptr_t m_handle;
    bool m_remove;
};

bool status(const Reply& reply, const char* expected)
{
    return reply && reply->reply().type() == HiRedisReplyView::Status && reply->reply().text() == expected;
}

struct PreviousValue
{
    bool present;
    std::string bytes;
    int64_t ttl;
};

// Read the values and remaining lifetimes at one Redis transaction boundary.
bool readBackup(HiRedis& redis, const std::string (&keys)[2], PreviousValue (&previous)[2])
{
    if (!status(redis.command("MULTI"), "OK")) return false;
    for (size_t i = 0; i < 2; ++i)
    {
        if (!status(redis.command(std::vector<std::string>{"GETRANGE", keys[i], "0",
            CStringManager::toStringInt64(maxSnapshotBytes)}), "QUEUED") ||
            !status(redis.command(std::vector<std::string>{"PTTL", keys[i]}), "QUEUED")) return false;
    }
    const Reply reply = redis.command("EXEC");
    if (!reply || reply->reply().size() != 4) return false;
    for (size_t i = 0; i < 2; ++i)
    {
        const HiRedisReplyView value = reply->reply().at(i * 2);
        const HiRedisReplyView ttl = reply->reply().at(i * 2 + 1);
        if (value.type() != HiRedisReplyView::String || ttl.type() != HiRedisReplyView::Integer) return false;
        previous[i].present = ttl.integer() != -2;
        previous[i].bytes = value.text();
        if (previous[i].bytes.size() > maxSnapshotBytes) return false;
        previous[i].ttl = ttl.integer();
    }
    return true;
}

bool writeBackup(RecoveryFile& file, const std::string (&keys)[2], const PreviousValue (&previous)[2])
{
    rapidjson::StringBuffer json;
    Writer writer(json);
    writer.StartArray();
    for (size_t i = 0; i < 2; ++i)
    {
        writer.StartObject();
        writer.Key("key"); writer.String(keys[i].c_str());
        writer.Key("value");
        if (previous[i].present) writer.String(CookHelper::base64Encode(previous[i].bytes).c_str());
        else writer.Null();
        writer.Key("ttlMilliseconds"); writer.Int64(previous[i].ttl);
        writer.EndObject();
    }
    writer.EndArray();
    return file.finish(json);
}

bool snapshotDigest(const std::string& snapshot, std::string& hex)
{
    NetInterfaceHashHandle hash = nullptr;
    if (NetInterface::hashCreate(&hash) != NI_OK) return false;
    bool ok = true;
    size_t offset = 0;
    while (ok && offset < snapshot.size())
    {
        const uint32_t count = static_cast<uint32_t>((std::min<size_t>)(65536, snapshot.size() - offset));
        ok = NetInterface::hashUpdate(hash, reinterpret_cast<const uint8_t*>(snapshot.data() + offset), count) == NI_OK;
        offset += count;
    }
    uint8_t digest[32];
    ok = ok && NetInterface::hashFinish(hash, digest, sizeof(digest)) == NI_OK;
    NetInterface::hashDestroy(hash);
    if (ok) hex = CStringManager::StrToHex(std::string(reinterpret_cast<const char*>(digest), sizeof(digest)));
    return ok;
}

// WATCH covers changes from the comparison through EXEC. A fresh connection is closed on every failure.
bool replaceSnapshot(HiRedis& redis, const std::string (&keys)[2], const PreviousValue (&previous)[2],
                     const std::string& snapshot, const std::string& version)
{
    if (!status(redis.command(std::vector<std::string>{"WATCH", keys[0], keys[1]}), "OK")) return false;
    for (size_t i = 0; i < 2; ++i)
    {
        const Reply current = redis.command(std::vector<std::string>{"GET", keys[i]});
        if (!current || current->reply().type() != (previous[i].present ? HiRedisReplyView::String : HiRedisReplyView::Nil) ||
            (previous[i].present && current->reply().text() != previous[i].bytes)) return false;
    }
    if (!status(redis.command("MULTI"), "OK") ||
        !status(redis.command(std::vector<std::string>{"MSET", keys[0], snapshot, keys[1], version}), "QUEUED")) return false;
    const Reply commit = redis.command("EXEC");
    return commit && commit->reply().size() == 1 && commit->reply().at(0).type() == HiRedisReplyView::Status &&
        commit->reply().at(0).text() == "OK";
}

bool writeReport(RecoveryFile& file, int64_t version, size_t bytes, const std::string& digest, const std::string (&keys)[2])
{
    rapidjson::StringBuffer json;
    Writer writer(json);
    writer.StartObject();
    writer.Key("snapshotVersion"); writer.Int64(version);
    writer.Key("snapshotBytes"); writer.Uint64(bytes);
    writer.Key("sha256"); writer.String(digest.c_str());
    writer.Key("mysqlMatchesRedis"); writer.Bool(true);
    writer.Key("rdbSaved"); writer.Bool(true);
    writer.Key("keysUpdated"); writer.StartArray(); writer.String(keys[0].c_str()); writer.String(keys[1].c_str()); writer.EndArray();
    writer.Key("otherKeysUntouched"); writer.Bool(true);
    writer.EndObject();
    if (!file.finish(json)) return false;
    std::cout << json.GetString() << std::endl;
    return true;
}
}

int CookStorageService::reconcileRedis(const std::vector<std::string>& arguments)
{
    std::string configPath, backupPath, reportPath;
    if (arguments.size() != 7) return fail(usage);
    for (size_t i = 1; i < arguments.size(); i += 2)
    {
        const std::string& option = arguments[i];
        std::string* target = nullptr;
        if (option == "--cook-config") target = &configPath;
        if (option == "--backup") target = &backupPath;
        if (option == "--report") target = &reportPath;
        if (!target || !target->empty() || arguments[i + 1].empty()) return fail(usage);
        *target = arguments[i + 1];
    }
    if (!g_config.initForRecovery(configPath)) return fail("Cannot read the specified Cook INI with MySQL and Redis settings.");
    RecoveryFile backup(backupPath);
    if (!backup.opened()) return fail("Backup path must be a new writable file.");
    RecoveryFile report(reportPath);
    if (!report.opened()) return fail("Report path must be a separate new writable file.");

    std::string snapshot, digest;
    int64_t version = 0;
    {
        MysqlCpp mysql;
        if (!mysql.connect(mysqlConfig(true)) || !readMysqlSnapshot(mysql, snapshot, version, nullptr) || version < 0)
            return fail("Cannot read the account_store snapshot and version from MySQL.");
    }
    if (snapshot.size() > maxSnapshotBytes) return fail("MySQL snapshot exceeds the 64 MiB recovery limit.");
    if (!snapshotDigest(snapshot, digest)) return fail("Cannot hash the MySQL snapshot.");
    HiRedis redis;
    if (!redis.init(redisConfig())) return fail("Cannot connect to the configured Redis database.");
    const std::string keys[2] = {redisSnapshotKey(), redisSnapshotVersionKey()};
    PreviousValue previous[2];
    if (!readBackup(redis, keys, previous) || !writeBackup(backup, keys, previous))
        return fail("Cannot read or save the Redis backup. No keys changed.");
    uint64_t before = 0;
    if (previous[1].present && !CStringManager::parseUnsigned64(previous[1].bytes, before))
        return fail("Invalid Redis version. Backup saved; no keys changed.");
    if (before > static_cast<uint64_t>(version)) return fail("Redis version is newer. Backup saved; no keys changed.");
    const std::string versionText = CStringManager::toStringInt64(version);
    if (!replaceSnapshot(redis, keys, previous, snapshot, versionText))
        return fail("Could not confirm the Redis transaction. Check the current keys against the backup.");
    const Reply check = redis.command(std::vector<std::string>{"MGET", keys[0], keys[1]});
    if (!check || check->reply().size() != 2 || check->reply().at(0).type() != HiRedisReplyView::String ||
        check->reply().at(1).type() != HiRedisReplyView::String || check->at(0) != snapshot || check->at(1) != versionText)
        return fail("Redis write completed but readback failed. Backup retained.");
    if (!status(redis.command("SAVE"), "OK")) return fail("Redis write completed but RDB persistence was not confirmed. Backup retained.");
    if (!writeReport(report, version, snapshot.size(), digest, keys)) return fail("Redis saved, but writing the report failed.");
    return 0;
}
