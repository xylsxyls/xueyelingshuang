#include "NetManagerTestSystem.h"

bool NetManagerTestSystem::commandArguments(int argc, char** argv, std::vector<std::string>& arguments)
{
    if (!CSystem::commandArguments(argc, argv, arguments))
    {
        return false;
    }
    if (!arguments.empty() && (arguments.front() == "--node-host" || arguments.front() == "--client-host"))
    {
        arguments.erase(arguments.begin());
    }
    return true;
}