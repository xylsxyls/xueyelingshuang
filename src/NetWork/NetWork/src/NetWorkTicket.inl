template<class Submit>
static int32_t NetWorkBeginTicket(NetWorkSenderState* client, bool overlaps, uint64_t& ticket, const Submit& submit)
{
    int32_t result = NI_INVALID_ARGUMENT;
    if (!overlaps)
    {
        ticket = 0;
        if (client && client->m_client && !client->m_client->onOwner())
        {
            try
            {
                result = submit(client->m_client->m_submission);
            }
            catch (...)
            {
                result = NI_NO_MEMORY;
            }
        }
        else if (client)
        {
            result = NI_INVALID_STATE;
        }
    }
    if (client)
    {
        client->m_lastError.store(result, std::memory_order_relaxed);
    }
    return result;
}