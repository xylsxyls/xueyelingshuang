#include "PlayerRequestCompletion.h"

PlayerRequestCompletion::PlayerRequestCompletion(const LumaPlayerCoreRequest& request,
    const LumaPlayerCoreCompletionCallback& callback,
    const std::shared_ptr<PlayerCompletionTask>& dispatcher) :
m_delivery(std::make_shared<PlayerCompletionDelivery>(request, callback)),
m_phases(0),
m_dispatcher(dispatcher)
{

}

PlayerRequestCompletion::~PlayerRequestCompletion()
{
    // 被替换、取消或投递异常的任务也能回收其预留额度。
    advance(SubmissionKnown | ExecutionFinished);
}

void PlayerRequestCompletion::submitted(bool accepted)
{
    advance(accepted ? SubmissionKnown | Accepted : SubmissionKnown);
}

void PlayerRequestCompletion::finish()
{
    advance(ExecutionFinished);
}

void PlayerRequestCompletion::advance(unsigned flags)
{
    const unsigned before = m_phases.fetch_or(flags, std::memory_order_acq_rel);
    const unsigned after = before | flags;
    const unsigned ready = SubmissionKnown | ExecutionFinished;
    if ((before & ready) != ready && (after & ready) == ready)
    {
        m_delivery->m_accepted = (after & Accepted) != 0;
        m_dispatcher->publish(m_delivery);
    }
}