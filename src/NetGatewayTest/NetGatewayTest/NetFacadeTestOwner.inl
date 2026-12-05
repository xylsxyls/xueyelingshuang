template<class Handle>
NetFacadeTestOwner<Handle>::NetFacadeTestOwner(Handle& handle, int32_t (*cleanup)(Handle&)) :
m_handle(handle), m_cleanup(cleanup)
{
}

template<class Handle>
NetFacadeTestOwner<Handle>::~NetFacadeTestOwner()
{
    if (m_handle == nullptr) { return; }
    try
    {
        if (m_cleanup(m_handle) != 0 || m_handle != nullptr)
        {
            std::fputs("Facade test resource cleanup failed\n", stderr);
        }
    }
    catch (...)
    {
        std::fputs("Facade test resource cleanup threw\n", stderr);
    }
}