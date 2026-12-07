#include "CookStorageService.h"
#include "LogManager/LogManagerAPI.h"

bool CookStorageService::loadVideoOptimization(const std::string& key, std::string& record)
{
    record.clear();
    if (key.size() != 64 || key.find_first_not_of("0123456789abcdef") != std::string::npos)
    {
        return false;
    }
    const std::shared_ptr<MysqlCpp> mysql = acquireMysql();
    if (!mysql)
    {
        return false;
    }
    const auto statement = mysql->prepare("SELECT recordValue FROM cook_video_optimization WHERE jobKey=?");
    if (!statement || !statement->isValid())
    {
        return false;
    }
    statement->setString(0, key);
    const auto rows = mysql->query(statement, true);
    if (!rows || !rows->isValid())
    {
        return false;
    }
    if (rows->next())
    {
        record = rows->getString("recordValue");
    }
    return record.size() <= 16384;
}

bool CookStorageService::saveVideoOptimization(const std::string& key, const std::string& record)
{
    if (key.size() != 64 || key.find_first_not_of("0123456789abcdef") != std::string::npos || record.size() > 16384)
    {
        return false;
    }
    const std::shared_ptr<MysqlCpp> mysql = acquireMysql();
    if (!mysql)
    {
        return false;
    }
    const auto statement = mysql->prepare("INSERT INTO cook_video_optimization(jobKey,recordValue,updateTime) VALUES(?,?,NOW()) ON DUPLICATE KEY UPDATE recordValue=VALUES(recordValue),updateTime=NOW()");
    if (!statement || !statement->isValid())
    {
        return false;
    }
    statement->setString(0, key);
    statement->setString(1, record);
    const MysqlCppExecuteResult result = mysql->executeUpdate(statement, true);
    if (!result.m_success)
    {
        LOGERROR("Video optimization record save failed key=%s error=%s", key.c_str(), result.m_errorMessage.c_str());
    }
    return result.m_success;
}