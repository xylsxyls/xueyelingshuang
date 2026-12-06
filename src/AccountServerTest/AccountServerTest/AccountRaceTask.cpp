#include "AccountRaceTask.h"
#include "CSystem/CSystemAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <sstream>

AccountRaceTask::AccountRaceTask(const std::string& path, const std::string& token, const AccountMathOrder& order, Semaphore& gate) :
    m_done(false), m_result(ACCOUNT_UNAVAILABLE), m_until(0), m_path(path), m_token(token), m_order(order), m_gate(gate), m_stop(false)
{
}

void AccountRaceTask::doTask()
{
    m_gate.wait();
    const NetInterfaceOrigin source = AccountDatabaseTestCases::origin(1, 0x11);
    try
    {
        for (uint32_t attempt = 0; attempt < 16 && !m_stop.load(); ++attempt)
        {
            AccountDatabase database(m_path, true);
            std::istringstream expression(m_order.m_question);
            int32_t left = 0;
            int32_t right = 0;
            char operation = 0;
            expression >> left >> operation >> right;
            const int32_t answer = operation == '+' ? left + right : operation == '-' ? left - right : left * right;
            const AccountMathOrder result = database.answerQuestion(m_token, source, PROJECT_COOK,
                m_order.m_orderId, m_order.m_questionId, answer, 1000);
            m_until.store(result.m_fulfilledUntil);
            m_result.store(result.m_result);
            if (result.m_result != ACCOUNT_BUSY)
            {
                break;
            }
            CSystem::Sleep(5);
        }
    }
    catch (...)
    {
        m_result.store(ACCOUNT_STORAGE_FAILED);
    }
    m_done.store(true);
}

void AccountRaceTask::stopTask()
{
    m_stop.store(true);
    m_gate.signal();
}