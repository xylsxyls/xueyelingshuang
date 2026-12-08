#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if (defined(__linux__) && !defined(__ANDROID__)) || (defined(__APPLE__) && !TARGET_OS_IPHONE)
#include "BatchPrinterPrintSpool.h"
#include "CSystem/CSystemAPI.h"
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

BatchPrinterPrintSpool::BatchPrinterPrintSpool(uint64_t memoryLimit) :
    m_file(-1), m_limit(memoryLimit), m_error(nullptr)
{
    const std::string exe = CSystem::currentExecutablePathUtf8();
    if (exe.empty() || exe.front() != '/') return;
    const std::string pattern = exe.substr(0, exe.rfind('/') + 1) + ".BatchPrinter-print-XXXXXX";
    m_path.assign(pattern.begin(), pattern.end());
    m_path.push_back(0);
    m_file = mkstemp(m_path.data());
    if (m_file >= 0) fcntl(m_file, F_SETFD, FD_CLOEXEC);
}

BatchPrinterPrintSpool::~BatchPrinterPrintSpool()
{
    if (m_file >= 0)
    {
        close(m_file);
        unlink(m_path.data());
    }
}

bool BatchPrinterPrintSpool::append(const void* bytes, size_t count)
{
    if (m_error) return false;
    if (!count) return true;
    const char* data = static_cast<const char*>(bytes);
    if (m_file < 0)
    {
        if (count <= m_limit - m_bytes.size())
        {
            try { m_bytes.insert(m_bytes.end(), data, data + count); return true; }
            catch (...) { /* C 绘制回调不得传播 C++ 异常。 */ }
        }
        m_error = "Cannot stage print PDF in memory; use a writable application directory";
        return false;
    }
    while (count)
    {
        const ssize_t wrote = write(m_file, data, count);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) { m_error = "Cannot write print PDF beside the application"; return false; }
        count -= static_cast<size_t>(wrote);
        data += wrote;
    }
    return true;
}

int BatchPrinterPrintSpool::submit(const char* printer, const char* title, int count, cups_option_t* options)
{
    if (m_error) return 0;
    if (m_file >= 0) return cupsPrintFile(printer, m_path.data(), title, count, options);
    const int job = cupsCreateJob(CUPS_HTTP_DEFAULT, printer, title, count, options);
    if (job <= 0) return 0;
    const bool started = cupsStartDocument(CUPS_HTTP_DEFAULT, printer, job, title, CUPS_FORMAT_PDF, 1) == HTTP_CONTINUE;
    if (started && cupsWriteRequestData(CUPS_HTTP_DEFAULT, m_bytes.data(), m_bytes.size()) == HTTP_CONTINUE)
    {
        const ipp_status_t finished = cupsFinishDocument(CUPS_HTTP_DEFAULT, printer);
        if (finished >= IPP_OK && finished <= IPP_OK_CONFLICT) return job;
    }
    m_error = "CUPS could not complete the print document";
    cupsCancelJob2(CUPS_HTTP_DEFAULT, printer, job, 0);
    return 0;
}

const char* BatchPrinterPrintSpool::error() const
{
    return m_error ? m_error : cupsLastErrorString();
}
#endif
