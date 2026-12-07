#include "CookServerTest.h"
#include "CookServerTestConfig.h"
#include "CookServerTestRunner.h"
#include "CookServerTestVideoCodecProbe.h"
#include <iostream>

int32_t runCookServerTest(int32_t argc, char* argv[])
{
	if (!g_cookServerTestConfig.init(argc, argv))
	{
		std::cout << "CookServerTest config init failed" << std::endl;
		return 1;
	}

	CookServerTestRunner runner;
	bool ok = runner.run();
	g_cookServerTestConfig.uninit();
	return ok ? 0 : 1;
}

int32_t main(int32_t argc, char* argv[])
{
    if (argc == 2 && std::string(argv[1]) == "--help")
    {
        std::cout << "CookServerTest [--host=IP] [--port=N] [--timeoutMs=N] [--resourceRoot=PATH] "
            "[--userPrefix=NAME] [--maxResponseBytes=N] [--stressThreads=N] [--stressLoops=N] "
            "[--noStress] [--allowDisabledVoice]\nCookServerTest --verify-playback FILE" << std::endl;
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--verify-playback")
        return CookServerTestVideoCodecProbe::verify(argv[2]);
	return runCookServerTest(argc, argv);
}