static bool RedirectServerTestOutput(FILE* stream, bool brokenPipe)
{
    if (std::fflush(stream) != 0)
    {
        return false;
    }
    int descriptors[2] = {};
#ifdef _WIN32
    if (_pipe(descriptors, 1024, _O_BINARY | _O_NOINHERIT) != 0)
    {
        return false;
    }
    const bool redirected = _dup2(descriptors[brokenPipe ? 1 : 0], _fileno(stream)) == 0;
    _close(descriptors[0]);
    _close(descriptors[1]);
#else
    if (pipe(descriptors) != 0)
    {
        return false;
    }
    const bool redirected = dup2(descriptors[brokenPipe ? 1 : 0], fileno(stream)) >= 0;
    close(descriptors[0]);
    close(descriptors[1]);
#endif
    return redirected;
}