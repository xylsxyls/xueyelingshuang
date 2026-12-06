template<class Sender, class Client>
AccountNetSenderAdapter<Sender, Client>::AccountNetSenderAdapter(Sender& sender, Client* client) :
m_sender(&sender), m_client(client), m_submit(&AccountNetSenderAdapter::submitPost)
{
}

template<class Sender, class Client>
AccountNetSenderAdapter<Sender, Client>::AccountNetSenderAdapter(Sender& sender, Client* client, bool useSend) :
m_sender(&sender), m_client(client),
m_submit(useSend ? &AccountNetSenderAdapter::submitSend : &AccountNetSenderAdapter::submitPost)
{
}

template<class Sender, class Client>
int32_t AccountNetSenderAdapter<Sender, Client>::begin(void* context, uint32_t product, uint32_t operation,
    uint32_t timeout, uint64_t* id)
{
    AccountNetSenderAdapter* binding = static_cast<AccountNetSenderAdapter*>(context);
    return binding->m_sender->beginRequest(binding->m_client, product, operation, timeout, *id);
}

template<class Sender, class Client>
int32_t AccountNetSenderAdapter<Sender, Client>::post(void* context, uint64_t id, const uint8_t* bytes, uint32_t size)
{
    AccountNetSenderAdapter* binding = static_cast<AccountNetSenderAdapter*>(context);
    return binding->m_submit(*binding, id, bytes, size);
}

template<class Sender, class Client>
int32_t AccountNetSenderAdapter<Sender, Client>::submitPost(AccountNetSenderAdapter& binding, uint64_t id,
    const uint8_t* bytes, uint32_t size)
{
    return binding.m_sender->postRequest(binding.m_client, id, bytes, size);
}

template<class Sender, class Client>
int32_t AccountNetSenderAdapter<Sender, Client>::submitSend(AccountNetSenderAdapter& binding, uint64_t id,
    const uint8_t* bytes, uint32_t size)
{
    return binding.m_sender->sendRequest(binding.m_client, id, bytes, size);
}

template<class Sender, class Client>
int32_t AccountNetSenderAdapter<Sender, Client>::cancel(void* context, uint64_t id)
{
    AccountNetSenderAdapter* binding = static_cast<AccountNetSenderAdapter*>(context);
    return binding->m_sender->cancelRequest(binding->m_client, id);
}

template<class Sender, class Client>
int32_t AccountNetSenderAdapter<Sender, Client>::bind(Account& account, AccountRequestPrepared prepared, void* context)
{
    if (m_client == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    AccountSenderCallbacks callbacks = {};
    callbacks.structSize = sizeof(callbacks);
    callbacks.version = 1;
    callbacks.context = this;
    callbacks.begin = &AccountNetSenderAdapter::begin;
    callbacks.post = &AccountNetSenderAdapter::post;
    callbacks.cancel = &AccountNetSenderAdapter::cancel;
    callbacks.prepared = prepared;
    callbacks.preparedContext = context;
    return account.bindSender(&callbacks);
}