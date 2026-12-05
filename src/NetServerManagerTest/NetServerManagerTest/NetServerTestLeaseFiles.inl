#ifndef _WIN32
static bool RemoveServerTestLeaseFile(const std::string& path)
{
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
    {
        return false;
    }
    struct stat file = {}, entry = {};
    const bool owned = flock(fd, LOCK_EX | LOCK_NB) == 0 && fstat(fd, &file) == 0 &&
        file.st_uid == geteuid() && file.st_nlink == 1 && S_ISREG(file.st_mode) &&
        lstat(path.c_str(), &entry) == 0 && file.st_dev == entry.st_dev && file.st_ino == entry.st_ino;
    const bool removed = owned && unlink(path.c_str()) == 0;
    return close(fd) == 0 && removed;
}
#endif

static bool ReleaseServerTestLease(const std::string& role, std::vector<uint64_t>& state)
{
    if (state.empty())
    {
        return true;
    }
    CSystem::releaseProcessLease(state);
#ifndef _WIN32
    const std::string pid = std::to_string(CSystem::currentProcessPid());
    const std::string base = "/tmp/xyls." + role;
    const bool ready = RemoveServerTestLeaseFile(base + ".ready." + pid);
    const bool owner = RemoveServerTestLeaseFile(base + ".test." + pid + ".lease");
    return ready && owner;
#else
    (void)role;
    return true;
#endif
}