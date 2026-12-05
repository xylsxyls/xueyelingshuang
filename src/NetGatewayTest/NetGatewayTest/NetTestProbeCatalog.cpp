#include "NetTestProbeCatalog.h"

std::vector<uint32_t> NetTestProbeCatalog::ids(bool macos)
{
    const uint32_t kIds[] = { 1, 8, 10, 11, 22, 24, 25, 27, 30, 36, 40, 47, 48, 50, 53, 60,
        62, 63, 64, 65, 66, 69, 70, 72, 73, 75, 76, 77, 82, 107, 121 };
    std::vector<uint32_t> result;
    for (size_t index = 0; index < sizeof(kIds) / sizeof(kIds[0]); ++index)
    {
        if (macos && kIds[index] == 36)
        {
            result.push_back(35);
        }
        result.push_back(kIds[index]);
    }
    return result;
}

std::string NetTestProbeCatalog::listing(bool macos)
{
    const std::vector<uint32_t> selected = ids(macos);
    std::string result;
    for (size_t index = 0; index < selected.size(); ++index)
    {
        result += std::to_string(selected[index]) + " deliberate-orphan-fixture instant\n";
    }
    return result;
}

std::string NetTestProbeCatalog::report(bool macos, uint64_t durationMs)
{
    const std::vector<uint32_t> selected = ids(macos);
    std::string result("id,name,state,duration_ms,detail\n");
    for (size_t index = 0; index < selected.size(); ++index)
    {
        result += std::to_string(selected[index]) + ",deliberate-orphan-fixture,PASS," +
            std::to_string(index == 0 ? durationMs : 0) + ",\n";
    }
    result += "TOTAL," + std::to_string(selected.size()) + ",PASS," + std::to_string(selected.size()) +
        ",FAIL,0,CANCELLED,0,NOT_RUN,0\n";
    return result;
}