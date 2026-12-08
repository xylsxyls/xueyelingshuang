#include "BatchPrinterServerSignal.h"

volatile std::sig_atomic_t BatchPrinterServerSignal::s_signal = 0;
std::atomic<bool> BatchPrinterServerSignal::s_console(false);

BatchPrinterServerSignal::BatchPrinterServerSignal() :
m_interrupt(SIG_ERR), m_terminate(SIG_ERR), m_installed(false)
{
    s_signal = 0;
    s_console.store(false);
    m_interrupt = std::signal(SIGINT, receive);
    m_terminate = std::signal(SIGTERM, receive);
    m_installed = m_interrupt != SIG_ERR && m_terminate != SIG_ERR;
#ifdef _WIN32
    m_installed = m_installed && SetConsoleCtrlHandler(console, TRUE) != FALSE;
#endif
}

BatchPrinterServerSignal::~BatchPrinterServerSignal()
{
#ifdef _WIN32
    if (m_installed) { SetConsoleCtrlHandler(console, FALSE); }
#endif
    if (m_interrupt != SIG_ERR) { std::signal(SIGINT, m_interrupt); }
    if (m_terminate != SIG_ERR) { std::signal(SIGTERM, m_terminate); }
}

bool BatchPrinterServerSignal::installed() const { return m_installed; }
bool BatchPrinterServerSignal::requested() const { return s_signal != 0 || s_console.load(); }
void BatchPrinterServerSignal::receive(int signal) { s_signal = signal; }

#ifdef _WIN32
BOOL WINAPI BatchPrinterServerSignal::console(DWORD event)
{
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_CLOSE_EVENT ||
        event == CTRL_SHUTDOWN_EVENT)
    {
        s_console.store(true);
        return TRUE;
    }
    return FALSE;
}
#endif