#pragma once
#include "LogOutput.h"
#include "LogTestMessage.pb.h"

class ScreenTask : public LogOutput
{
public:
    void doTask() override;

private:
    logtest::LogTestMessage m_message;
};