template<class System>
auto NetClientAtomicAccess::open(const std::string& path, uint32_t words, std::vector<uint64_t>& state, int selected) -> decltype(System::openSharedAtomicFile(path, words, state))
{
    (void)selected;
    return System::openSharedAtomicFile(path, words, state);
}

template<class System>
auto NetClientAtomicAccess::open(const std::string& path, uint32_t words, std::vector<uint64_t>& state, long selected) -> bool
{
    (void)selected;
    (void)path;
    (void)words;
    (void)state;
    return false;
}

template<class System>
auto NetClientAtomicAccess::read(const std::vector<uint64_t>& state, uint32_t index, uint64_t& value, int selected) -> decltype(System::readSharedAtomicFile(state, index, value))
{
    (void)selected;
    return System::readSharedAtomicFile(state, index, value);
}

template<class System>
auto NetClientAtomicAccess::read(const std::vector<uint64_t>& state, uint32_t index, uint64_t& value, long selected) -> bool
{
    (void)selected;
    (void)state;
    (void)index;
    (void)value;
    return false;
}

template<class System>
auto NetClientAtomicAccess::exchange(const std::vector<uint64_t>& state, uint32_t index, uint64_t& expected, uint64_t desired, int selected) -> decltype(System::compareExchangeSharedAtomicFile(state, index, expected, desired))
{
    (void)selected;
    return System::compareExchangeSharedAtomicFile(state, index, expected, desired);
}

template<class System>
auto NetClientAtomicAccess::exchange(const std::vector<uint64_t>& state, uint32_t index, uint64_t& expected, uint64_t desired, long selected) -> int32_t
{
    (void)selected;
    (void)state;
    (void)index;
    (void)expected;
    (void)desired;
    return -1;
}

template<class System>
auto NetClientAtomicAccess::close(std::vector<uint64_t>& state, int selected) -> decltype(System::closeSharedAtomicFile(state))
{
    (void)selected;
    return System::closeSharedAtomicFile(state);
}

template<class System>
auto NetClientAtomicAccess::close(std::vector<uint64_t>& state, long selected) -> bool
{
    (void)selected;
    (void)state;
    return state.empty();
}

template<class System>
auto NetClientAtomicAccess::boot(std::string& identity, int selected) -> decltype(System::systemBootIdentity(identity))
{
    (void)selected;
    return System::systemBootIdentity(identity);
}

template<class System>
bool NetClientAtomicAccess::boot(std::string& identity, long selected)
{
    (void)selected;
    identity.clear();
    return false;
}