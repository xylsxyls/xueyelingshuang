#include "CookStepSettingsCodec.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "CookHelper.h"
#include "CookServerHelper.h"
#include <algorithm>
#include <set>

int32_t CookStepSettingsCodec::planStoveCount(const std::string& json)
{
    RapidJsonCpp fields;
    RapidJsonDocument document;
    if (!fields.parse(json) || !document.parse(json)) return 0;
    if (!fields.hasMember("stoveCount")) return 2;
    const int32_t count = document.getIntOrDefault("stoveCount", 0);
    return count >= 1 && count <= 8 ? count : 0;
}

bool CookStepSettingsCodec::readStoves(const RapidJsonValue& value, const char* name, std::vector<int32_t>& stoves)
{
    const RapidJsonValue field = value.getValue(name);
    if (!field.isArray() || field.size() > 8) return false;
    RapidJsonCpp array;
    if (!array.parse(field.toString())) return false;
    const auto items = array.toArray();
    std::set<int32_t> unique;
    stoves.clear();
    for (size_t index = 0; index < items.size(); ++index)
    {
        const int32_t number = items[index].toIntOrDefault(-1);
        if (number < 1 || number > 8 || !unique.insert(number).second) return false;
        stoves.push_back(number);
    }
    std::sort(stoves.begin(), stoves.end());
    return true;
}

bool CookStepSettingsCodec::read(const RapidJsonValue& value, CookTask& task, std::string& message)
{
    RapidJsonCpp fields;
    if (!fields.parse(value.toString())) { message = "Invalid step settings"; return false; }
    const bool supplied = fields.hasMember("preparationSeconds") || fields.hasMember("stoveStarts") || fields.hasMember("stoveEnds");
    task.m_stepSettingsSpecified = supplied;
    if (!supplied) return normalize(task, message);
    if (!fields.hasMember("preparationSeconds") || !readStoves(value, "stoveStarts", task.m_stoveStarts) ||
        !readStoves(value, "stoveEnds", task.m_stoveEnds))
    {
        message = "Provide preparationSeconds and distinct stoveStarts/stoveEnds arrays with IDs 1 to 8";
        return false;
    }
    task.m_preparationSeconds = value.getIntOrDefault("preparationSeconds", -1);
    if (task.m_preparationSeconds < 0 || task.m_preparationSeconds > 86400)
    {
        message = "Invalid preparationSeconds";
        return false;
    }
    task.m_stovesExplicit = true;
    return normalize(task, message);
}

CookStepSettings CookStepSettingsCodec::effective(const CookTask& task)
{
    CookStepSettings settings = task;
    settings.m_preparationSeconds = task.m_active ? 0 : task.m_preparationSeconds;
    if (!settings.m_stovesExplicit && task.m_resource == "stove")
    {
        settings.m_stoveStarts.assign(1, 1);
        settings.m_stoveEnds.assign(1, 1);
    }
    return settings;
}

void CookStepSettingsCodec::write(RapidJsonValue& value, const CookTask& task)
{
    const CookStepSettings settings = effective(task);
    value.addInt("preparationSeconds", settings.m_preparationSeconds);
    RapidJsonValue starts, ends;
    starts.setArray(); ends.setArray();
    for (size_t index = 0; index < settings.m_stoveStarts.size(); ++index) starts.pushInt(settings.m_stoveStarts[index]);
    for (size_t index = 0; index < settings.m_stoveEnds.size(); ++index) ends.pushInt(settings.m_stoveEnds[index]);
    value.addValue("stoveStarts", starts);
    value.addValue("stoveEnds", ends);
}

bool CookStepSettingsCodec::normalize(CookTask& task, std::string& message)
{
    if (task.m_active) task.m_preparationSeconds = 0;
    else if (task.m_preparationSeconds < 5 || task.m_preparationSeconds > 86400)
    {
        message = "Background preparation must be between 5 and 86400 seconds";
        return false;
    }
    task.m_voiceText = CookServerHelper::joinJsonUtf8Text(task.m_title, task.m_detail.empty() ? "" : "。", task.m_detail);
    return true;
}

bool CookStepSettingsCodec::readOverrides(const std::string& json, PersonalizationConfig& config, std::string& message)
{
    RapidJsonDocument document;
    RapidJsonCpp fields;
    if (!document.parse(json) || !fields.parse(json)) return false;
    if (!fields.hasMember("stepSettingsOverrides")) return true;
    const auto entries = document.getArrayValueOrEmpty("stepSettingsOverrides");
    if (!document.getValue("stepSettingsOverrides").isArray() || entries.size() > 256) return false;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const std::string id = entries[i].getStringOrDefault("taskId", "");
        CookTask task;
        task.m_active = false;
        if (id.empty() || id.size() > 256 || config.m_stepSettingsOverrides.count(id) != 0 ||
            !read(entries[i], task, message) || !task.m_stepSettingsSpecified) return false;
        config.m_stepSettingsOverrides[id] = task;
    }
    return true;
}

RapidJsonValue CookStepSettingsCodec::overridesToJson(const PersonalizationConfig& config)
{
    RapidJsonValue values;
    values.setArray();
    for (auto it = config.m_stepSettingsOverrides.begin(); it != config.m_stepSettingsOverrides.end(); ++it)
    {
        CookTask task;
        static_cast<CookStepSettings&>(task) = it->second;
        RapidJsonValue value;
        value.setObject();
        value.addString("taskId", it->first);
        write(value, task);
        values.pushValue(value);
    }
    return values;
}

void CookStepSettingsCodec::applyOverrides(const PersonalizationConfig& config, CookTask& task)
{
    for (auto it = config.m_stepSettingsOverrides.begin(); it != config.m_stepSettingsOverrides.end(); ++it)
    {
        if (CookHelper::taskIdMatches(task, it->first)) static_cast<CookStepSettings&>(task) = it->second;
    }
    if (task.m_active) task.m_preparationSeconds = 0;
}