#ifndef _WIN32
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#endif
#include "CSystem.h"
#include <cstring>
#include <climits>
#include <cstdlib>
#include <memory>
#include <utility>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <unistd.h>
#endif
#include <system_error>
#if CSYSTEM_HAS_DESKTOP_API && !defined(_WIN32)
#include <spawn.h>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern "C" char** environ;
#endif
// POSIX 监视记录保存直接子进程号和退出结果。非负结果已经由 waitpid 回收。
using OwnedChildMonitor = std::pair<pid_t, int32_t>;
static const int32_t kChildRunning = -1;
static const int32_t kChildUnwaitable = -2;
#endif
#if CSYSTEM_HAS_NATIVE_API
#include <algorithm>
#include <limits.h>
#ifdef _WIN32
#include <shellapi.h>
#include <intrin.h>
#include <sddl.h>
#include <fcntl.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#endif
#if (_MSC_VER >= 1800 || defined(__unix__) || defined(__APPLE__))
#include <thread>
#endif
#ifdef _MSC_VER
#include <objbase.h>
#include <direct.h>
#include <io.h>
#include <conio.h>
#include <tlhelp32.h>
#include <tchar.h>
#include <shlobj.h>
#include <psapi.h>
#include <dshow.h>
#include <comdef.h>
#include <wrl/client.h>
#include <SetupAPI.h>
#pragma comment(lib, "strmiids.lib")
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma warning(disable: 4200)
#elif defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#include <pwd.h>
#include <termios.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <codecvt>
#include <dirent.h>
#include <dlfcn.h>
#include <string.h>
#endif
#include <fstream>
#include <locale>
#include <sstream>
#include <queue>
#include <iostream>
#include <iterator>
#include <cctype>
#include <functional>
#ifdef _WIN32
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#elif defined(__APPLE__)
#include <Security/SecRandom.h>
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
#include <linux/random.h>
#endif
#ifdef __APPLE__
#include <TargetConditionals.h>
#include <mach/mach.h>
#include <sys/attr.h>
#include <sys/sysctl.h>
#if !TARGET_OS_IPHONE
#include <sys/proc.h>
#include <libproc.h>
#endif
#include <mach-o/dyld.h>
#include <uuid/uuid.h>
#endif
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#if defined(__unix__) || defined(__APPLE__)
#include <signal.h>
#endif

#ifdef _MSC_VER
RECT CSystem::GetTaskbarRect()
{
    HWND h = ::FindWindowA("Shell_TrayWnd", "");
    RECT r = { 0, 0, 0, 0 };
    if (h != nullptr)
    {
        ::GetWindowRect(h, &r);
    }
    return r;
}

RECT CSystem::GetWindowResolution()
{
    int screenwidth_real = ::GetSystemMetrics(SM_CXSCREEN);
    int screenheight_real = ::GetSystemMetrics(SM_CYSCREEN);
    RECT rectResult;
    rectResult.left = 0;
    rectResult.top = 0;
    rectResult.right = screenwidth_real;
    rectResult.bottom = screenheight_real;
    return rectResult;
}

POINT CSystem::taskbarRightBottomPoint()
{
    RECT rect = { 0, 0, 0, 0 };
    ::GetWindowRect(::FindWindowA("Shell_TrayWnd", ""), &rect);
    RECT screenRect = { 0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN) };

    //分4种情况，任务栏可能出现在左侧上侧右侧底侧
    //右侧
    if (rect.left != screenRect.left)
    {
        POINT point = { rect.left, screenRect.bottom };
        return point;
    }
    //底侧
    else if (rect.top != screenRect.top)
    {
        POINT point = { screenRect.right, rect.top };
        return point;
    }
    //上侧左侧和其余情况一律从右下角弹出
    else
    {
        POINT point = { screenRect.right, screenRect.bottom };
        return point;
    }
}

POINT CSystem::screenCenterPoint()
{
    int32_t screenwidth_real = ::GetSystemMetrics(SM_CXSCREEN);
    int32_t screenheight_real = ::GetSystemMetrics(SM_CYSCREEN);
    POINT point = { screenwidth_real / 2, screenheight_real / 2 };
    return point;
}

void CSystem::setClipboardData(HWND hWnd, const std::string& str)
{
    if (hWnd == nullptr)
    {
        return;
    }
    HGLOBAL data = ::GlobalAlloc(GMEM_MOVEABLE, str.size() + 1);
    if (data == nullptr)
    {
        return;
    }
    std::unique_ptr<void, decltype(&::GlobalFree)> owned(data, ::GlobalFree);
    void* text = ::GlobalLock(data);
    if (text == nullptr)
    {
        return;
    }
    std::memcpy(text, str.c_str(), str.size() + 1);
    ::GlobalUnlock(data);
    if (::OpenClipboard(hWnd))
    {
        if (::EmptyClipboard() && ::SetClipboardData(CF_TEXT, data) != nullptr)
        {
            owned.release();
        }
        ::CloseClipboard();
    }
}

std::string CSystem::GetClipboardData(HWND hWnd)
{
    if (!::OpenClipboard(hWnd))
    {
        return "";
    }
    const auto closeClipboard = [](void*) { ::CloseClipboard(); };
    std::unique_ptr<void, decltype(closeClipboard)> clipboard(&hWnd, closeClipboard);
    HANDLE data = ::GetClipboardData(CF_TEXT);
    if (data == nullptr)
    {
        return "";
    }
    const size_t size = ::GlobalSize(data);
    const char* text = static_cast<const char*>(::GlobalLock(data));
    if (text == nullptr)
    {
        return "";
    }
    std::unique_ptr<void, decltype(&::GlobalUnlock)> locked(data, ::GlobalUnlock);
    const char* end = static_cast<const char*>(std::memchr(text, 0, size));
    return end == nullptr ? "" : std::string(text, end);
}

HWND CSystem::GetConsoleHwnd()
{
    return ::GetConsoleWindow();
}

HWND CSystem::GetHwndByProcessId(uint32_t dwProcessId)
{
    std::pair<uint32_t, HWND> query(dwProcessId, nullptr);
    ::EnumWindows(findWindowCallback, reinterpret_cast<LPARAM>(&query));
    return query.second;
}

HWND CSystem::findVisibleWindowByProcessId(uint32_t processId)
{
    if (processId == 0)
    {
        return nullptr;
    }
    std::pair<uint32_t, HWND> query(processId, nullptr);
    EnumWindows(findVisibleWindowCallback, reinterpret_cast<LPARAM>(&query));
    return query.second;
}

std::string CSystem::GetRegOcxPath(const std::string& classid)
{
    if (classid.empty() || classid.find('\0') != std::string::npos || classid.find_first_of("{}\\/") != std::string::npos)
    {
        return "";
    }
    const std::string key = "CLSID\\{" + classid + "}\\InprocServer32";
    DWORD bytes = 0;
    if (::RegGetValueA(HKEY_CLASSES_ROOT, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS)
    {
        return "";
    }
    // 让系统展开 REG_EXPAND_SZ，并按实际字节数读取当前注册表视图中的路径。
    std::vector<char> buffer;
    while (bytes > buffer.size())
    {
        buffer.resize(bytes);
        const LONG result = ::RegGetValueA(HKEY_CLASSES_ROOT, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buffer.data(), &bytes);
        if (result == ERROR_SUCCESS)
        {
            const std::string path(buffer.data());
            return path.substr(0, nativeFileNameOffset(path));
        }
        if (result != ERROR_MORE_DATA)
        {
            break;
        }
    }
    return "";
}

void* CSystem::ForbidRedir()
{
    if (GetSystemBits() != 64)
    {
        return nullptr;
    }
    void* oldValue = nullptr;
    Wow64DisableWow64FsRedirection(&oldValue);
    return oldValue;
}

void CSystem::RecoveryRedir(void* oldValue)
{
    if (GetSystemBits() != 64)
    {
        return;
    }
    Wow64RevertWow64FsRedirection(oldValue);
}

int CSystem::GetVisibleHeight()
{
    return GetSystemMetrics(SM_CYFULLSCREEN);
}

void CSystem::OpenWebPage(const std::string& webPage)
{
    ShellExecuteA(NULL, "open", webPage.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

bool CSystem::isMouseLeftDown()
{
    return ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 1 : 0);
}

bool CSystem::isMouseRightDown()
{
    return ((::GetAsyncKeyState(VK_RBUTTON) & 0x8000) ? 1 : 0);
}

bool CSystem::isMouseMidDown()
{
    return ((::GetAsyncKeyState(VK_MBUTTON) & 0x8000) ? 1 : 0);
}

bool CSystem::ShellCopy(const char* from, const char* dest)
{
    if (from == nullptr || dest == nullptr || *from == '\0' || *dest == '\0')
    {
        return false;
    }
    const size_t fromLen = std::strlen(from);
    const size_t destLen = std::strlen(dest);
    if (fromLen >= MAX_PATH || destLen >= MAX_PATH)
    {
        return false;
    }

    // Shell 的路径列表以双 NUL 结束，并要求使用 Windows 目录分隔符。
    char source[MAX_PATH + 1] = {};
    char destination[MAX_PATH + 1] = {};
    std::replace_copy(from, from + fromLen, source, '/', '\\');
    std::replace_copy(dest, dest + destLen, destination, '/', '\\');
    SHFILEOPSTRUCTA fileOp = {};
    fileOp.wFunc = FO_COPY;
    fileOp.pFrom = source;
    fileOp.pTo = destination;
    fileOp.fFlags = FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR;
    return ::SHFileOperationA(&fileOp) == 0 && !fileOp.fAnyOperationsAborted;
}

uint32_t CSystem::processFirstPid(const std::wstring& processNameW)
{
    if (processNameW.empty())
    {
        return 0;
    }
    HANDLE hSnapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE)
    {
        return 0;
    }
    std::unique_ptr<void, decltype(&::CloseHandle)> snapshot(hSnapshot, &::CloseHandle);
    PROCESSENTRY32W pe = { sizeof(pe) };
    for (BOOL ret = Process32FirstW(hSnapshot, &pe); ret; ret = ::Process32NextW(hSnapshot, &pe))
    {
        if (processNameW == pe.szExeFile)
        {
            return pe.th32ProcessID;
        }
    }
    return 0;
}

std::vector<uint32_t> CSystem::processPid(const std::wstring& processNameW)
{
    std::vector<uint32_t> result;
    if (processNameW.empty())
    {
        return result;
    }
    HANDLE hSnapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE)
    {
        return result;
    }
    std::unique_ptr<void, decltype(&::CloseHandle)> snapshot(hSnapshot, &::CloseHandle);
    PROCESSENTRY32W pe = { sizeof(pe) };
    for (BOOL ret = Process32FirstW(hSnapshot, &pe); ret; ret = ::Process32NextW(hSnapshot, &pe))
    {
        if (processNameW == pe.szExeFile)
        {
            result.push_back(pe.th32ProcessID);
        }
    }
    return result;
}

std::wstring CSystem::processNameW(uint32_t pid)
{
    std::wstring result;
    PROCESSENTRY32W pe32 = { 0 };
    HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE)
    {
        std::unique_ptr<void, decltype(&::CloseHandle)> owned(snapshot, &::CloseHandle);
        pe32.dwSize = sizeof(PROCESSENTRY32W);
        if (::Process32FirstW(snapshot, &pe32))
        {
            do{
                if (pe32.th32ProcessID == pid)
                {
                    result = pe32.szExeFile;
                    break;
                }
            } while (::Process32NextW(snapshot, &pe32));
        }
    }
    return result;
}

std::vector<std::string> CSystem::processMountDll(uint32_t pid)
{
    std::vector<std::string> result;
    HANDLE hShot = ::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
    if (hShot == INVALID_HANDLE_VALUE)
    {
        return result;
    }

    std::unique_ptr<void, decltype(&::CloseHandle)> snapshot(hShot, &::CloseHandle);
    MODULEENTRY32 te = { sizeof(te) };
    BOOL bRet = ::Module32First(hShot, &te);
    while (bRet)
    {
        // 快照的短名称可能从双字节字符中间截断；完整路径可用时按系统字符边界取末段。
        std::string module(te.szExePath);
        if (!module.empty() && module.size() < sizeof(te.szExePath) - 1)
        {
            module.erase(0, nativeFileNameOffset(module));
        }
        else
        {
            module = te.szModule;
        }
        result.push_back(std::move(module));
        bRet = ::Module32Next(hShot, &te);
    }
    return result;
}

std::vector<std::string> CSystem::allCameraName()
{
    std::vector<std::string> result;
    const HRESULT initialized = ::CoInitialize(nullptr);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE)
    {
        return result;
    }
    // 先取得 COM 初始化的所有权，异常展开时先释放接口，再还原本线程的 COM 计数。
    const auto uninitialize = [](void*) { ::CoUninitialize(); };
    std::unique_ptr<void, decltype(uninitialize)> apartment(SUCCEEDED(initialized) ? &result : nullptr, uninitialize);
    Microsoft::WRL::ComPtr<ICreateDevEnum> devices;
    Microsoft::WRL::ComPtr<IEnumMoniker> enumeration;
    if (FAILED(::CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(devices.GetAddressOf()))) ||
        devices->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, enumeration.GetAddressOf(), 0) != S_OK)
    {
        return result;
    }
    Microsoft::WRL::ComPtr<IMoniker> moniker;
    while (enumeration->Next(1, moniker.ReleaseAndGetAddressOf(), nullptr) == S_OK)
    {
        Microsoft::WRL::ComPtr<IPropertyBag> properties;
        if (FAILED(moniker->BindToStorage(nullptr, nullptr, IID_PPV_ARGS(properties.GetAddressOf()))))
        {
            continue;
        }
        _variant_t value;
        HRESULT status = properties->Read(L"Description", &value, nullptr);
        if (FAILED(status))
        {
            value.Clear();
            status = properties->Read(L"FriendlyName", &value, nullptr);
        }
        if (SUCCEEDED(status) && value.vt == VT_BSTR && value.bstrVal != nullptr)
        {
            std::unique_ptr<char[]> name(_com_util::ConvertBSTRToString(value.bstrVal));
            if (name)
            {
                result.emplace_back(name.get());
            }
        }
    }
    return result;
}

std::map<std::string, std::vector<std::string>> CSystem::allDeviceInfo()
{
    std::map<std::string, std::vector<std::string>> allDeviceInfo;
    DWORD dwFlag = (DIGCF_ALLCLASSES | DIGCF_PRESENT);
    HDEVINFO hDevInfo = ::SetupDiGetClassDevs(NULL, NULL, NULL, dwFlag);
    if (INVALID_HANDLE_VALUE == hDevInfo)
    {
        return allDeviceInfo;
    }

    std::unique_ptr<void, decltype(&::SetupDiDestroyDeviceInfoList)> devices(hDevInfo, &::SetupDiDestroyDeviceInfoList);
    SP_DEVINFO_DATA sDevInfoData = {};
    sDevInfoData.cbSize = sizeof(SP_DEVINFO_DATA);

    //Device Identification Strings
    char szDIS[MAX_PATH] = {};

    for (int i = 0; ::SetupDiEnumDeviceInfo(hDevInfo, i, &sDevInfoData); i++)
    {
        if (!::SetupDiGetDeviceInstanceIdA(hDevInfo, &sDevInfoData, szDIS, sizeof(szDIS), nullptr))
        {
            continue;
        }

        std::vector<std::string> vecDeviceInfo;
        split(vecDeviceInfo, szDIS, '\\');
        if (vecDeviceInfo.empty())
        {
            continue;
        }
        allDeviceInfo[vecDeviceInfo[0]].push_back(szDIS);
    }
    return allDeviceInfo;
}
#endif

#if CSYSTEM_HAS_DESKTOP_API
double CSystem::GetCPUSpeedGHz()
{
#ifdef _WIN32
    HKEY key = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
        0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
    {
        return 0;
    }
    DWORD mhz = 0, bytes = sizeof(mhz), type = 0;
    const LONG status = ::RegQueryValueExW(key, L"~MHz", nullptr, &type, reinterpret_cast<BYTE*>(&mhz), &bytes);
    ::RegCloseKey(key);
    return status == ERROR_SUCCESS && type == REG_DWORD && bytes == sizeof(mhz) ? mhz / 1000.0 : 0.0;
#elif defined(__APPLE__)
    uint64_t hz = 0;
    size_t bytes = sizeof(hz);
    return ::sysctlbyname("hw.cpufrequency", &hz, &bytes, nullptr, 0) == 0 && bytes == sizeof(hz) ? hz / 1e9 : 0.0;
#else
    std::ifstream source("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq");
    uint64_t khz = 0;
    return source >> khz ? khz / 1e6 : 0.0;
#endif
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

#ifdef _WIN32
/** 计算一次 Windows 相对等待已经经过的毫秒数，用于补足提前唤醒的余量。
@param [in] begin,frequency 单调性能计数器的起点及每秒频率
@return 自起点经过的毫秒数，保留不足一毫秒的部分
*/
double CSystem::windowsWaitElapsed(const LARGE_INTEGER& begin, const LARGE_INTEGER& frequency)
{
    LARGE_INTEGER end;
    ::QueryPerformanceCounter(&end);
    return static_cast<double>(end.QuadPart - begin.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
}
#endif

void CSystem::Sleep(long long milliseconds)
{
#ifdef _WIN32
    if (milliseconds <= 0)
    {
        ::Sleep(0);
        return;
    }
    // Windows 可在请求间隔结束前的系统节拍唤醒。用单调性能计数器补足余量；
    // 每段最多 INFINITE - 1 毫秒，所有正的 long long 输入均为有限等待。
    LARGE_INTEGER frequency;
    ::QueryPerformanceFrequency(&frequency);
    while (milliseconds > 0)
    {
        const DWORD interval = static_cast<DWORD>((std::min<long long>)(milliseconds, INFINITE - 1));
        LARGE_INTEGER begin;
        ::QueryPerformanceCounter(&begin);
        DWORD remaining = interval;
        for (;;)
        {
            ::Sleep(remaining);
            const double elapsed = windowsWaitElapsed(begin, frequency);
            if (elapsed >= interval) { break; }
            remaining = interval - static_cast<DWORD>(elapsed);
        }
        milliseconds -= interval;
    }
#elif defined(__unix__) || defined(__APPLE__)
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
#endif
}

#ifdef _WIN32
BOOL CALLBACK CSystem::initializeTimerResolution(PINIT_ONCE once, PVOID parameter, PVOID* context)
{
    (void)once;
    (void)parameter;
    (void)context;
    try
    {
        wchar_t directory[MAX_PATH] = {};
        const UINT length = ::GetSystemDirectoryW(directory, MAX_PATH);
        if (length == 0 || length >= MAX_PATH)
        {
            return TRUE;
        }
        const std::wstring path = std::wstring(directory, length) + L"\\winmm.dll";
        HMODULE module = ::LoadLibraryW(path.c_str());
        if (module == nullptr)
        {
            return TRUE;
        }
        typedef UINT(WINAPI* PeriodFunction)(UINT);
        PeriodFunction beginPeriod = reinterpret_cast<PeriodFunction>(::GetProcAddress(module, "timeBeginPeriod"));
        PeriodFunction endPeriod = reinterpret_cast<PeriodFunction>(::GetProcAddress(module, "timeEndPeriod"));
        const bool active = beginPeriod != nullptr && endPeriod != nullptr && beginPeriod(1) == 0;
        // InitOnce串行创建，shared_ptr在模块卸载时成对归还计时精度并释放系统模块。
        /** 归还本模块持有的系统计时精度租约
        @param [in] value 由shared_ptr独占管理的系统模块句柄
        */
        static std::shared_ptr<void> s_resolution(module, [endPeriod, active](void* value)
        {
            if (active)
            {
                endPeriod(1);
            }
            ::FreeLibrary(static_cast<HMODULE>(value));
        });
        return TRUE;
    }
    catch (...)
    {
        // shared_ptr构造失败也会调用删除器，不能让异常穿过Windows回调边界。
        return FALSE;
    }
}

void CSystem::sleepWithTimerResolution(uint32_t milliseconds)
{
    if (milliseconds != 0)
    {
        static INIT_ONCE s_legacyTimerOnce = INIT_ONCE_STATIC_INIT;
        ::InitOnceExecuteOnce(&s_legacyTimerOnce, initializeTimerResolution, nullptr, nullptr);
    }
    CSystem::Sleep(milliseconds);
}
#endif

void CSystem::sleepPrecise(uint32_t milliseconds)
{
#ifdef _WIN32
    typedef HANDLE(WINAPI* CreateTimer)(LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);
    CreateTimer createTimer = reinterpret_cast<CreateTimer>(
        ::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "CreateWaitableTimerExW"));
    if (milliseconds > 0 && createTimer != nullptr)
    {
        HANDLE timer = createTimer(nullptr, nullptr, 0x00000002, TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (timer != nullptr)
        {
            LARGE_INTEGER due = {};
            due.QuadPart = -static_cast<LONGLONG>(milliseconds) * 10000;
            const bool elapsed = ::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) != FALSE &&
                ::WaitForSingleObject(timer, INFINITE) == WAIT_OBJECT_0;
            ::CloseHandle(timer);
            if (elapsed)
            {
                return;
            }
        }
    }
    sleepWithTimerResolution(milliseconds);
#else
    Sleep(milliseconds);
#endif
}

std::string CSystem::uuid(int flag)
{
#ifdef _WIN32
    char buffer[64] = { 0 };
    GUID guid;
    if (CoCreateGuid(&guid))
    {
        return "";
    }
    std::string strFormat = "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x";
    if (flag == 0)
    {
        strFormat = "%08x%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x";
    }
    _snprintf(buffer, sizeof(buffer),
        strFormat.c_str(),
        guid.Data1, guid.Data2, guid.Data3,
        guid.Data4[0], guid.Data4[1], guid.Data4[2],
        guid.Data4[3], guid.Data4[4], guid.Data4[5],
        guid.Data4[6], guid.Data4[7]);
    return buffer;
#elif defined(__ANDROID__)
    uint8_t value[16] = {};
    if (!secureRandomBytes(value, sizeof(value)))
    {
        return "";
    }
    value[6] = static_cast<uint8_t>((value[6] & 0x0f) | 0x40);
    value[8] = static_cast<uint8_t>((value[8] & 0x3f) | 0x80);
    const char kHex[] = "0123456789abcdef";
    std::string result;
    result.reserve(flag == 0 ? 32 : 36);
    for (size_t index = 0; index < sizeof(value); ++index)
    {
        if (flag != 0 && (index == 4 || index == 6 || index == 8 || index == 10))
        {
            result.push_back('-');
        }
        result.push_back(kHex[value[index] >> 4]);
        result.push_back(kHex[value[index] & 0x0f]);
    }
    return result;
#elif defined(__APPLE__)
    uuid_t value;
    uuid_generate_random(value);
    char buffer[37] = {};
    uuid_unparse_lower(value, buffer);
    std::string result(buffer);
    if (flag == 0)
    {
        result.erase(std::remove(result.begin(), result.end(), '-'), result.end());
    }
    return result;
#elif defined(__unix__)
    std::string result = CSystem::readFile("/proc/sys/kernel/random/uuid");
    if(result.empty())
    {
        return "";
    }
    result.pop_back();
    if (flag == 0)
    {
        for(auto it = result.begin();it != result.end();)
        {
            if(*it == '-')
            {
                it = result.erase(it);
                continue;
            }
            ++it;
        }
    }
    return result;
#endif
}

void CSystem::CopyFileOver(const std::string& dstFile, const std::string& srcFile, bool over)
{
    if (srcFile.empty() || dstFile.empty() || srcFile.find('\0') != std::string::npos ||
        dstFile.find('\0') != std::string::npos) { return; }
#ifdef _WIN32
    ::CopyFileA(srcFile.c_str(), dstFile.c_str(), over == false);
#elif defined(__unix__) || defined(__APPLE__)
    // 用描述符确认类型后再截断；非阻塞打开避免等候 FIFO 的另一端。
    const int sourceFd = ::open(srcFile.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (sourceFd < 0)
    {
        return;
    }
    std::unique_ptr<FILE, int(*)(FILE*)> source(::fdopen(sourceFd, "rb"), std::fclose);
    if (!source)
    {
        ::close(sourceFd);
        return;
    }
    struct stat from = {}, to = {};
    if (::fstat(sourceFd, &from) != 0 || !S_ISREG(from.st_mode))
    {
        return;
    }
    const int fd = ::open(dstFile.c_str(), O_WRONLY | O_CREAT | O_NONBLOCK | O_CLOEXEC | (over ? 0 : O_EXCL), 0666);
    if (fd < 0)
    {
        return;
    }
    std::unique_ptr<FILE, int(*)(FILE*)> destination(::fdopen(fd, "wb"), std::fclose);
    if (!destination)
    {
        ::close(fd);
        return;
    }
    if (::fstat(fd, &to) != 0 || !S_ISREG(to.st_mode) ||
        (from.st_dev == to.st_dev && from.st_ino == to.st_ino) || ::ftruncate(fd, 0) != 0)
    {
        return;
    }
    char block[16384];
    size_t count;
    while ((count = std::fread(block, 1, sizeof(block), source.get())) != 0)
    {
        if (std::fwrite(block, 1, count, destination.get()) != count) { return; }
    }
#endif
}

int CSystem::GetSystemBits()
{
#if defined(_WIN64)
    return 64;
#elif defined(_WIN32)
    // 32 位进程也可能运行在 ARM64 的 x86 仿真层，须查询宿主系统。
    wchar_t directory[1];
    if (::GetSystemWow64DirectoryW(directory, 1) != 0)
    {
        return 64;
    }
    return ::GetLastError() == ERROR_CALL_NOT_IMPLEMENTED ? 32 : 0;
#elif defined(__unix__) || defined(__APPLE__)
    return sizeof(void*) * 8;
#endif
}

void CSystem::OutputMap(const std::map<std::string, std::string>& stringMap, const std::string& path)
{
    if (path.find('\0') != std::string::npos) { return; }
    std::ofstream file;
    if (!path.empty()) { file.open(path.c_str(), std::ios_base::binary | std::ios_base::app); }
    for (auto itData = stringMap.begin(); itData != stringMap.end(); ++itData)
    {
        if (path.empty())
        {
            const std::string line = "[" + itData->first + "] = " + itData->second + "\n";
            std::fwrite(line.data(), 1, line.size(), stdout);
        }
        else
        {
            file << "[" << itData->first << "] = " << itData->second << "\n";
        }
    }
}

void CSystem::OutputVector(const std::vector<std::string>& stringVector, const std::string& path)
{
    if (path.find('\0') != std::string::npos) { return; }
    std::ofstream file;
    if (!path.empty()) { file.open(path.c_str(), std::ios_base::binary | std::ios_base::app); }
    for (auto itData = stringVector.begin(); itData != stringVector.end(); ++itData)
    {
        if (path.empty())
        {
            const std::string line = *itData + "\n";
            std::fwrite(line.data(), 1, line.size(), stdout);
        }
        else
        {
            file << *itData << "\n";
        }
    }
}

#if CSYSTEM_HAS_DESKTOP_API
void CSystem::ClearScanf()
{
    ClearScanf(&std::getchar);
}

void CSystem::ClearScanf(int (*readCharacter)())
{
    if (readCharacter == nullptr)
    {
        return;
    }
    int ch;
    do
    {
        ch = readCharacter();
    } while (ch != '\n' && ch != EOF);
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

std::vector<std::string> CSystem::exeParam(int argc, char** argv)
{
    std::vector<std::string> result;
#ifdef _WIN32
    argc = __argc;
    argv = __argv;
#endif
    if (argv == nullptr)
    {
        return result;
    }
    for (int32_t index = 0; index < argc; ++index)
    {
        if (argv[index] == nullptr)
        {
            return std::vector<std::string>();
        }
        result.emplace_back(argv[index]);
    }
    return result;
}

#if CSYSTEM_HAS_DESKTOP_API
std::string CSystem::PasswordScanf()
{
#ifdef _WIN32
    char returnCode = '\r';
    char backspace = 8;
#elif defined(__unix__) || defined(__APPLE__)
    char returnCode = '\n';
    char backspace = 127;
#endif
    std::string password;
    int ch;
    while ((ch = CSystem::getConsoleCharacter()) != EOF && ch != returnCode)
    {
        //不是Backspace就录入
        if (ch != backspace)
        {
            password.push_back(static_cast<char>(ch));
            //并且输出*号
            putchar('*');
        }
        else
        {
            //这里是删除一个，我们通过输出回撤符 /b，回撤一格，
            putchar('\b');
            //再显示空格符把刚才的*给盖住，
            putchar(' ');
            //然后再 回撤一格等待录入。
            putchar('\b');
            if (!password.empty())
            {
                password.pop_back();
            }
        }
    }
    printf("\n");
    return password;
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

#if !defined(__APPLE__) || !TARGET_OS_IPHONE
int32_t CSystem::SystemCommand(const std::string& command, std::string& result, bool isShowCmd)
{
    if (command.empty() || command.find('\0') != std::string::npos)
    {
        return -1;
    }
    // 命令可能引用 result，清空输出前先保留输入。
    const std::string text(command);
    result.clear();
#ifdef _WIN32
    if (!isShowCmd)
    {
        std::vector<char> arguments(text.begin(), text.end());
        arguments.push_back('\0');
        SECURITY_ATTRIBUTES security = {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE readHandle = nullptr, writeHandle = nullptr;
        if (!::CreatePipe(&readHandle, &writeHandle, &security, 0)) { return -1; }
        typedef std::unique_ptr<void, decltype(&::CloseHandle)> Handle;
        Handle reader(readHandle, ::CloseHandle), writer(writeHandle, ::CloseHandle);
        if (!::SetHandleInformation(readHandle, HANDLE_FLAG_INHERIT, 0)) { return -1; }
        // 只允许本次子进程继承自己的标准流，其他并发调用的管道不能延迟本次 EOF。
        HANDLE input = nullptr;
        const HANDLE standard = ::GetStdHandle(STD_INPUT_HANDLE);
        if (standard == nullptr || standard == INVALID_HANDLE_VALUE ||
            !::DuplicateHandle(::GetCurrentProcess(), standard, ::GetCurrentProcess(), &input, 0, TRUE, DUPLICATE_SAME_ACCESS))
        {
            input = ::CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING, 0, nullptr);
            if (input == INVALID_HANDLE_VALUE) { return -1; }
        }
        Handle childInput(input, ::CloseHandle);
        SIZE_T attributeBytes = 0;
        ::InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
        if (attributeBytes == 0) { return -1; }
        std::vector<unsigned char> storage(attributeBytes);
        STARTUPINFOEXA startup = {};
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!::InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeBytes)) { return -1; }
        HANDLE streams[] = {input, writeHandle};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.hStdInput = input;
        startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = writeHandle;
        startup.StartupInfo.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
        startup.StartupInfo.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION child = {};
        const bool started = ::UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            streams, sizeof(streams), nullptr, nullptr) && ::CreateProcessA(nullptr, arguments.data(), nullptr, nullptr,
            TRUE, EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &child);
        ::DeleteProcThreadAttributeList(startup.lpAttributeList);
        if (!started) { return -1; }
        Handle process(child.hProcess, ::CloseHandle), thread(child.hThread, ::CloseHandle);
        writer.reset();
        char buffer[4096];
        DWORD received = 0;
        for (;;)
        {
            if (!::ReadFile(reader.get(), buffer, sizeof(buffer), &received, nullptr))
            {
                if (::GetLastError() != ERROR_BROKEN_PIPE) { return -1; }
                break;
            }
            if (received == 0) { break; }
            result.append(buffer, received);
        }
        DWORD code = 0;
        if (::WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0 || !::GetExitCodeProcess(process.get(), &code)) { return -1; }
        return static_cast<int32_t>(code);
    }
    std::unique_ptr<FILE, int(*)(FILE*)> pipe(_popen(text.c_str(), "rb"), _pclose);
#else
    (void)isShowCmd;
    std::unique_ptr<FILE, int(*)(FILE*)> pipe(::popen(text.c_str(), "r"), ::pclose);
#endif
    if (!pipe) { return -1; }
    char bytes[4096];
    size_t count;
    while ((count = std::fread(bytes, 1, sizeof(bytes), pipe.get())) != 0) { result.append(bytes, count); }
    if (std::ferror(pipe.get())) { return -1; }
    const int status = pipe.get_deleter()(pipe.release());
#ifdef _WIN32
    return status;
#else
    if (status == -1) { return -1; }
    if (WIFEXITED(status)) { return WEXITSTATUS(status); }
    return WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1;
#endif
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

uint32_t CSystem::SystemThreadId()
{
#ifdef _WIN32
    return ::GetCurrentThreadId();
#elif defined(__APPLE__)
    uint64_t id = 0;
    pthread_threadid_np(nullptr, &id);
    return static_cast<uint32_t>(id);
#elif defined(__linux__)
    return static_cast<uint32_t>(syscall(SYS_gettid));
#else
    return static_cast<uint32_t>(std::hash<std::thread::id>()(std::this_thread::get_id()));
#endif
}

int32_t CSystem::GetCPUCoreCount()
{
#ifdef _WIN32
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors;
#elif defined(__unix__) || defined(__APPLE__)
    return static_cast<int32_t>(std::thread::hardware_concurrency());
#endif
}

#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
int32_t CSystem::GetSystemVersionNum()
{
#ifdef _WIN32
    DWORD dwVersion = 0;
    HMODULE hinstDLL = LoadLibraryExW(L"kernel32.dll", NULL, LOAD_LIBRARY_AS_DATAFILE);
    if (hinstDLL != NULL)
    {
        HRSRC hResInfo = FindResource(hinstDLL, MAKEINTRESOURCE(VS_VERSION_INFO), RT_VERSION);
        if (hResInfo != NULL)
        {
            HGLOBAL hResData = LoadResource(hinstDLL, hResInfo);
            if (hResData != NULL)
            {
                static const WCHAR wszVerInfo[] = L"VS_VERSION_INFO";
                const uint8_t* bytes = static_cast<const uint8_t*>(LockResource(hResData));
                const DWORD resourceSize = SizeofResource(hinstDLL, hResInfo);
                const size_t keyOffset = 3 * sizeof(WORD);
                const size_t valueOffset = (keyOffset + sizeof(wszVerInfo) + 3) & ~static_cast<size_t>(3);
                // 版本资源的值按DWORD对齐，使用SDK类型读取，不在实现中另定义结构体。
                if (bytes != nullptr && resourceSize >= valueOffset + sizeof(VS_FIXEDFILEINFO))
                {
                    WORD valueLength = 0;
                    WCHAR key[ARRAYSIZE(wszVerInfo)] = {};
                    std::memcpy(&valueLength, bytes + sizeof(WORD), sizeof(valueLength));
                    std::memcpy(key, bytes + keyOffset, sizeof(key));
                    key[ARRAYSIZE(key) - 1] = L'\0';
                    if (lstrcmpiW(key, wszVerInfo) == 0 && valueLength >= sizeof(VS_FIXEDFILEINFO))
                    {
                        VS_FIXEDFILEINFO value = {};
                        std::memcpy(&value, bytes + valueOffset, sizeof(value));
                        dwVersion = value.dwFileVersionMS;
                    }
                }
            }
        }
        FreeLibrary(hinstDLL);
    }
    return dwVersion;
#elif defined(__unix__) || defined(__APPLE__)
    const std::string result = readFile("/etc/issue");

    std::vector<std::string> vec;
    split(vec, result, ' ');
    if(vec.size() < 2)
    {
        return 0;
    }
    std::vector<std::string> vecOs;
    split(vecOs, vec[1], '.');
    if(vecOs.size() < 2)
    {
        return 0;
    }
    return atoi((vecOs[0] + vecOs[1]).c_str());
#endif
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

uint32_t CSystem::currentProcessPid()
{
#ifdef _WIN32
    return GetCurrentProcessId();
#elif defined(__unix__) || defined(__APPLE__)
    return getpid();
#endif
}

bool CSystem::processIdentity(uint32_t processId, uint64_t& identity)
{
    identity = 0;
    if (processId == 0)
    {
        return false;
    }
#ifdef CSYSTEM_SHARED_IDENTITY
    const uint64_t self = mobileSelfIdentity();
    if (self == 0)
    {
        return false;
    }
    if (processId == static_cast<uint32_t>(CSystem::currentProcessPid()))
    {
        identity = self;
        return true;
    }
    if (processId > static_cast<uint32_t>(INT32_MAX) || CSystem::processDefinitelyExited(processId))
    {
        return false;
    }
    try
    {
        return readProcessIdentity(processId, identity);
    }
    catch (...)
    {
        identity = 0;
        return false;
    }
#elif defined(_WIN32)
    HANDLE process = ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, processId);
    if (process == nullptr)
    {
        process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    }
    if (process == nullptr)
    {
        return false;
    }
    FILETIME created = {}, exited = {}, kernel = {}, user = {};
    const bool success = ::GetProcessTimes(process, &created, &exited, &kernel, &user) != FALSE;
    ::CloseHandle(process);
    if (success)
    {
        identity = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    }
    return success && identity != 0;
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
    try
    {
        std::ifstream input((std::string("/proc/") + std::to_string(processId) + "/stat").c_str());
        const std::string line((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (input.bad() || line.empty())
        {
            return false;
        }
        // comm允许空格及括号，最后一个右括号之后才是固定字段3。
        size_t cursor = line.rfind(')');
        if (cursor == std::string::npos)
        {
            return false;
        }
        ++cursor;
        for (int32_t field = 3; field <= 22; ++field)
        {
            cursor = line.find_first_not_of(' ', cursor);
            if (cursor == std::string::npos)
            {
                return false;
            }
            const size_t end = line.find(' ', cursor);
            if (field == 22)
            {
                // 内核记录中starttime后仍有字段；截短数字或读取失败不能成为新进程身份。
                if (end == std::string::npos || line[cursor] < '0' || line[cursor] > '9')
                {
                    return false;
                }
                char* tail = nullptr;
                errno = 0;
                const uint64_t parsed = std::strtoull(line.c_str() + cursor, &tail, 10);
                if (errno != 0 || parsed == 0 || tail == line.c_str() + cursor || *tail != ' ')
                {
                    return false;
                }
                identity = parsed;
                return true;
            }
            if (end == std::string::npos)
            {
                return false;
            }
            cursor = end + 1;
        }
    }
    catch (...)
    {
        identity = 0;
    }
    return false;
#elif defined(__APPLE__) && !TARGET_OS_IPHONE
    struct proc_bsdinfo info = {};
    if (::proc_pidinfo(static_cast<int32_t>(processId), PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info))
    {
        return false;
    }
    identity = static_cast<uint64_t>(info.pbi_start_tvsec) * 1000000 + info.pbi_start_tvusec;
    return identity != 0;
#else
    return false;
#endif
}

int32_t CSystem::processInstanceState(uint32_t processId, uint64_t identity)
{
    if (processId == 0 || processId > static_cast<uint32_t>(INT32_MAX) || identity == 0) { return -1; }
#ifdef _WIN32
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, processId);
    if (process == nullptr)
    {
        if (GetLastError() == ERROR_INVALID_PARAMETER) { return 0; }
        return processDefinitelyExited(processId) ? 0 : -1;
    }
    FILETIME created = {}, exited = {}, kernel = {}, user = {};
    const bool known = GetProcessTimes(process, &created, &exited, &kernel, &user) != FALSE;
    const DWORD state = WaitForSingleObject(process, 0);
    CloseHandle(process);
    const uint64_t birth = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    if (state == WAIT_OBJECT_0 || (known && birth != 0 && birth != identity)) { return 0; }
    return state == WAIT_TIMEOUT && known && birth == identity ? 1 : -1;
#else
    if (processDefinitelyExited(processId)) { return 0; }
    uint64_t current = 0;
    if (processIdentity(processId, current)) { return current == identity ? 1 : 0; }
    return processDefinitelyExited(processId) ? 0 : -1;
#endif
}

bool CSystem::processDefinitelyExited(uint32_t processId)
{
    if (processId == 0 || processId > static_cast<uint32_t>(INT32_MAX))
    {
        return false;
    }
#ifdef _WIN32
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, processId);
    if (process == nullptr)
    {
        return GetLastError() == ERROR_INVALID_PARAMETER;
    }
    const DWORD state = WaitForSingleObject(process, 0);
    CloseHandle(process);
    return state == WAIT_OBJECT_0;
#elif defined(__unix__) || defined(__APPLE__)
#if defined(__linux__)
    try
    {
        std::ifstream input((std::string("/proc/") + std::to_string(processId) + "/stat").c_str());
        const std::string line((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (!input.bad() && linuxProcessStatExited(line))
        {
            return true;
        }
    }
    catch (...) { /* 查询失败不据此判定进程死亡。 */ }
#elif defined(__APPLE__) && !TARGET_OS_IPHONE
    // Darwin对尚未被父进程回收的僵尸执行kill(pid, 0)仍返回成功。
    // 仅完整且明确的SZOMB记录可判定退出；权限失败、截短记录和暂停状态不回收。
    int query[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(processId) };
    struct kinfo_proc info = {};
    size_t bytes = sizeof(info);
    if (::sysctl(query, 4, &info, &bytes, nullptr, 0) == 0 && bytes == sizeof(info) && info.kp_proc.p_stat == SZOMB)
    {
        return true;
    }
#endif
    if (::kill(static_cast<pid_t>(processId), 0) == 0)
    {
        return false;
    }
    return errno == ESRCH;
#else
    return false;
#endif
}

#if !defined(__APPLE__) || !TARGET_OS_IPHONE
uint32_t CSystem::processFirstPid(const std::string& processName)
{
#ifdef _WIN32
    if (processName.empty())
    {
        return 0;
    }
    HANDLE hSnapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE)
    {
        return 0;
    }
    std::unique_ptr<void, decltype(&::CloseHandle)> snapshot(hSnapshot, &::CloseHandle);
    PROCESSENTRY32 pe = { sizeof(pe) };
    for (BOOL ret = Process32First(hSnapshot, &pe); ret; ret = ::Process32Next(hSnapshot, &pe))
    {
        if (processName == pe.szExeFile)
        {
            return pe.th32ProcessID;
        }
    }
    return 0;
#else
    const std::vector<uint32_t> matches = processPid(processName);
    return matches.empty() ? 0 : matches.front();
#endif
}

std::vector<uint32_t> CSystem::processPid(const std::string& processName)
{
#ifdef _WIN32
    std::vector<uint32_t> result;
    if (processName.empty())
    {
        return result;
    }
    HANDLE hSnapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE)
    {
        return result;
    }
    std::unique_ptr<void, decltype(&::CloseHandle)> snapshot(hSnapshot, &::CloseHandle);
    PROCESSENTRY32 pe = { sizeof(pe) };
    for (BOOL ret = Process32First(hSnapshot, &pe); ret; ret = ::Process32Next(hSnapshot, &pe))
    {
        if (processName == pe.szExeFile)
        {
            result.push_back(pe.th32ProcessID);
        }
    }
    return result;
#elif defined(__APPLE__)
    std::vector<uint32_t> matches;
    if (processName.empty() || processName.find('/') != std::string::npos || processName.find('\0') != std::string::npos)
    {
        return matches;
    }
    const int count = proc_listallpids(nullptr, 0);
    if (count <= 0 || count > 65408)
    {
        return matches;
    }
    std::vector<int> pids(static_cast<size_t>(count) + 128);
    const int copied = proc_listallpids(pids.data(), static_cast<int>(pids.size() * sizeof(int)));
    if (copied <= 0)
    {
        return matches;
    }
    for (size_t index = 0; index < pids.size() && index < static_cast<size_t>(copied); ++index)
    {
        if (pids[index] <= 0)
        {
            continue;
        }
        char path[PROC_PIDPATHINFO_MAXSIZE] = {};
        if (proc_pidpath(pids[index], path, sizeof(path)) <= 0)
        {
            continue;
        }
        const char* separator = std::strrchr(path, '/');
        if (processName == (separator == nullptr ? path : separator + 1))
        {
            matches.push_back(static_cast<uint32_t>(pids[index]));
        }
    }
    return matches;
#elif defined(__linux__)
    std::vector<uint32_t> matches;
    if (processName.empty() || processName.find('/') != std::string::npos || processName.find('\0') != std::string::npos)
    {
        return matches;
    }
    std::unique_ptr<DIR, int(*)(DIR*)> processes(::opendir("/proc"), ::closedir);
    if (!processes) { return matches; }
    while (dirent* entry = ::readdir(processes.get()))
    {
        if (entry->d_name[0] < '1' || entry->d_name[0] > '9') { continue; }
        char* end = nullptr;
        const unsigned long pid = std::strtoul(entry->d_name, &end, 10);
        if (*end == '\0' && pid <= INT32_MAX && CSystem::processName(static_cast<uint32_t>(pid)) == processName)
        {
            matches.push_back(static_cast<uint32_t>(pid));
        }
    }
    std::sort(matches.begin(), matches.end(), std::greater<uint32_t>());
    return matches;
#endif
}

std::string CSystem::processName(uint32_t pid)
{
#ifdef _WIN32
    HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return "";
    }
    std::unique_ptr<void, decltype(&::CloseHandle)> owned(snapshot, &::CloseHandle);
    PROCESSENTRY32 entry = { sizeof(entry) };
    for (BOOL available = ::Process32First(snapshot, &entry); available; available = ::Process32Next(snapshot, &entry))
    {
        if (entry.th32ProcessID == pid)
        {
            return entry.szExeFile;
        }
    }
    return "";
#elif defined(__APPLE__) && !TARGET_OS_IPHONE
    if (pid == 0 || pid > INT32_MAX)
    {
        return "";
    }
    char name[PROC_PIDPATHINFO_MAXSIZE] = {};
    const int count = ::proc_pidpath(static_cast<int>(pid), name, sizeof(name));
    if (count > 0 && static_cast<size_t>(count) < sizeof(name))
    {
        // Darwin 的文件名可以包含反斜杠，只有斜杠分隔目录。
        const char* separator = std::strrchr(name, '/');
        return separator == nullptr ? name : separator + 1;
    }
    const int shortCount = ::proc_name(static_cast<int>(pid), name, sizeof(name));
    return shortCount > 0 && static_cast<size_t>(shortCount) < sizeof(name) ?
        std::string(name, shortCount) : std::string();
#elif defined(__linux__)
    if (pid == 0 || pid > INT32_MAX) { return ""; }
    // argv[0] 单独以 NUL 结尾。后继参数可含斜杠，不能当作可执行文件名。
    std::ifstream command(("/proc/" + std::to_string(pid) + "/cmdline").c_str(), std::ios::binary);
    std::string first;
    if (!std::getline(command, first, '\0')) { return ""; }
    const size_t separator = first.rfind('/');
    return separator == std::string::npos ? first : first.substr(separator + 1);
#endif
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

#if defined(_WIN32) || defined(__linux__)
uint64_t CSystem::currentMemory()
{
#ifdef _MSC_VER
    PROCESS_MEMORY_COUNTERS pmc = {};
    return GetProcessMemoryInfo(::GetCurrentProcess(), &pmc, sizeof(pmc)) ? pmc.WorkingSetSize : 0;
#elif defined(__unix__) || defined(__APPLE__)
    std::string stat_info = CSystem::readFile("/proc/self/status");
    const std::string key = "VmRSS:";
    size_t first = stat_info.find(key);
    if (first == std::string::npos)
    {
        return 0;
    }
    size_t valueStart = first + key.size();
    size_t valueEnd = stat_info.find_first_of('\n', valueStart);
    std::string memory = stat_info.substr(valueStart, valueEnd == std::string::npos ? std::string::npos : valueEnd - valueStart);
    return strtoull(memory.c_str(), nullptr, 10) * 1024;
#endif
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

bool CSystem::queryMemoryAvailability(uint64_t& physicalBytes, uint64_t& availableBytes, uint64_t& virtualBytes)
{
    return memoryAvailabilitySnapshot(physicalBytes, availableBytes, virtualBytes, nullptr);
}

bool CSystem::queryMemoryAvailability(uint64_t& physicalBytes, uint64_t& availableBytes, uint64_t& virtualBytes, uint64_t& commitBytes)
{
    return memoryAvailabilitySnapshot(physicalBytes, availableBytes, virtualBytes, &commitBytes);
}

bool CSystem::memoryAvailabilitySnapshot(uint64_t& physicalBytes, uint64_t& availableBytes, uint64_t& virtualBytes, uint64_t* commitBytes)
{
    if (commitBytes)
    {
        *commitBytes = 0;
    }
    physicalBytes = 0;
    availableBytes = 0;
    virtualBytes = 0;
    if (&physicalBytes == &availableBytes || &physicalBytes == &virtualBytes || &availableBytes == &virtualBytes ||
        commitBytes == &physicalBytes || commitBytes == &availableBytes || commitBytes == &virtualBytes)
    {
        return false;
    }
#ifdef _WIN32
    MEMORYSTATUSEX state = {};
    state.dwLength = sizeof(state);
    if (!GlobalMemoryStatusEx(&state))
    {
        return false;
    }
    physicalBytes = state.ullTotalPhys;
    availableBytes = commitBytes ? state.ullAvailPhys : (std::min)(state.ullAvailPhys, state.ullAvailPageFile);
    if (commitBytes)
    {
        *commitBytes = state.ullAvailPageFile;
    }
    virtualBytes = state.ullAvailVirtual;
#elif defined(__APPLE__)
    uint64_t total = 0;
    size_t size = sizeof(total);
    if (sysctlbyname("hw.memsize", &total, &size, nullptr, 0) != 0)
    {
        return false;
    }
    vm_statistics64_data_t statistics = {};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    const mach_port_t host = mach_host_self();
    const kern_return_t result = host_statistics64(host, HOST_VM_INFO64,
        reinterpret_cast<host_info64_t>(&statistics), &count);
    mach_port_deallocate(mach_task_self(), host);
    if (result != KERN_SUCCESS)
    {
        return false;
    }
    physicalBytes = total;
    availableBytes = (static_cast<uint64_t>(statistics.free_count) + statistics.inactive_count) * vm_page_size;
    virtualBytes = UINT64_MAX;
    if (commitBytes)
    {
        *commitBytes = UINT64_MAX;
    }
#elif defined(__linux__)
    int policy = -1;
    FILE* settings = commitBytes ? fopen("/proc/sys/vm/overcommit_memory", "r") : nullptr;
    if (settings != nullptr)
    {
        if (fscanf(settings, "%d", &policy) != 1)
        {
            policy = -1;
        }
        fclose(settings);
    }
    uint64_t total = 0, available = UINT64_MAX, limit = UINT64_MAX, committed = UINT64_MAX;
    FILE* info = fopen("/proc/meminfo", "r");
    if (info != nullptr)
    {
        char line[128];
        while (fgets(line, sizeof(line), info) != nullptr)
        {
            char name[32], unit[8];
            unsigned long long kib = 0;
            if (sscanf(line, "%31[^:]: %llu %7s", name, &kib, unit) != 3 ||
                strcmp(unit, "kB") != 0 || kib > UINT64_MAX / 1024)
            {
                continue;
            }
            const uint64_t bytes = static_cast<uint64_t>(kib) * 1024;
            if (strcmp(name, "MemTotal") == 0)
            {
                total = bytes;
            }
            else if (strcmp(name, "MemAvailable") == 0)
            {
                available = bytes;
            }
            else if (strcmp(name, "CommitLimit") == 0)
            {
                limit = bytes;
            }
            else if (strcmp(name, "Committed_AS") == 0)
            {
                committed = bytes;
            }
            if (total && available != UINT64_MAX && (policy != 2 || (limit != UINT64_MAX && committed != UINT64_MAX)))
            {
                break;
            }
        }
        fclose(info);
    }
    if (policy == 2 && (limit == UINT64_MAX || committed == UINT64_MAX))
    {
        return false;
    }
    // 旧内核没有 MemAvailable，受限环境也可能无法读取 procfs。
    if (total == 0 || available > total)
    {
        const long page = sysconf(_SC_PAGESIZE);
        if (page <= 0)
        {
            return false;
        }
        if (total == 0)
        {
            const long pages = sysconf(_SC_PHYS_PAGES);
            if (pages <= 0 || static_cast<uint64_t>(pages) > UINT64_MAX / page)
            {
                return false;
            }
            total = static_cast<uint64_t>(pages) * page;
        }
        if (available > total)
        {
            const long pages = sysconf(_SC_AVPHYS_PAGES);
            if (pages < 0 || static_cast<uint64_t>(pages) > total / page)
            {
                return false;
            }
            available = static_cast<uint64_t>(pages) * page;
        }
    }
    physicalBytes = total;
    availableBytes = available;
    virtualBytes = UINT64_MAX;
    if (commitBytes)
    {
        *commitBytes = policy == 2 ? (limit > committed ? limit - committed : 0) : UINT64_MAX;
    }
#else
    return false;
#endif
    return true;
}

uint64_t CSystem::monotonicMilliseconds()
{
#ifdef _WIN32
    return ::GetTickCount64();
#else
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}
#endif // CSYSTEM_NATIVE_API

std::string CSystem::absolutePath(const std::string& path)
{
    if (path.empty() || path.find('\0') != std::string::npos)
    {
        return "";
    }
#ifdef _WIN32
    const DWORD size = GetFullPathNameA(path.c_str(), 0, nullptr, nullptr);
    if (size == 0)
    {
        return "";
    }
    std::vector<char> buffer(size);
    const DWORD length = GetFullPathNameA(path.c_str(), size, buffer.data(), nullptr);
    return length && length < size ? std::string(buffer.data(), length) : "";
#else
    if (path[0] == '/')
    {
        return path;
    }
    std::unique_ptr<char, decltype(&std::free)> cwd(getcwd(nullptr, 0), &std::free);
    if (!cwd)
    {
        return "";
    }
    size_t begin = 0;
    while (path.compare(begin, 2, "./") == 0)
    {
        begin += 2;
        while (begin < path.size() && path[begin] == '/')
        {
            ++begin;
        }
    }
    std::string absolute(cwd.get());
    if (begin != path.size() && path.compare(begin, std::string::npos, ".") != 0)
    {
        if (absolute.back() != '/')
        {
            absolute.push_back('/');
        }
        absolute.append(path, begin, std::string::npos);
    }
    return absolute;
#endif
}

intptr_t CSystem::createDurableFile(const std::string& path)
{
    if (path.empty() || path.find('\0') != std::string::npos)
    {
        return -1;
    }
#ifdef __EMSCRIPTEN__
    return EM_ASM_INT({
        try {
            var path = UTF8ToString(Number($0));
            var parent = FS.lookupPath(path, {parent:true, follow:true}).node;
            if (!parent.mount.type.realPath || typeof require !== 'function') return -1;
            var disk = require('fs');
            var host = require('path').join(parent.mount.type.realPath(parent), path.slice(path.lastIndexOf('/') + 1));
            // NODEFS 的 mknod 可能先按覆盖模式创建文件。直接在宿主排他占用名称。
            var fd = disk.openSync(host, 'wx+', 438);
            try {
                disk.fsyncSync(fd);
                if (process.platform !== 'win32') {
                    var directory = disk.openSync(parent.mount.type.realPath(parent), 'r');
                    try { disk.fsyncSync(directory); } finally { disk.closeSync(directory); }
                }
                return FS.open(path, 'r+').fd;
            } catch (e) {
                disk.unlinkSync(host);
                return -1;
            } finally { disk.closeSync(fd); }
        } catch (e) { return -1; }
    }, path.c_str());
#elif defined(_WIN32)
    return reinterpret_cast<intptr_t>(CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
#else
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd >= 0 && !syncParentDirectory(path))
    {
        close(fd);
        unlink(path.c_str());
        return -1;
    }
    return fd;
#endif
}

bool CSystem::syncDurableFile(intptr_t handle)
{
#ifndef _WIN32
    if (handle < 0 || handle > INT_MAX)
    {
        return false;
    }
#endif
#ifdef __EMSCRIPTEN__
    return EM_ASM_INT({
        try {
            var stream = FS.getStream($0);
            if (!stream || !Number.isInteger(stream.nfd) || typeof require !== 'function') return 0;
            require('fs').fsyncSync(stream.nfd);
            return 1;
        } catch (e) { return 0; }
    }, static_cast<int>(handle)) != 0;
#elif defined(_WIN32)
    return flushFileHandle(handle);
#else
    int result;
    do
    {
#ifdef F_FULLFSYNC
        result = fcntl(static_cast<int>(handle), F_FULLFSYNC);
#else
        result = fsync(static_cast<int>(handle));
#endif
    } while (result < 0 && errno == EINTR);
    return result == 0;
#endif
}

bool CSystem::movePathIfAbsent(const std::string& source, const std::string& destination)
{
    if (source.empty() || destination.empty() || source.find('\0') != std::string::npos || destination.find('\0') != std::string::npos)
    {
        return false;
    }
#ifdef __EMSCRIPTEN__
    return EM_ASM_INT({
        try {
            var from = UTF8ToString(Number($0));
            var to = UTF8ToString(Number($1));
            var node = FS.lookupPath(from, {follow:false}).node;
            var parent = FS.lookupPath(to, {parent:true, follow:true}).node;
            if (node.mount !== parent.mount || !parent.mount.type.realPath || typeof require !== 'function') return 0;
            var disk = require('fs');
            var oldPath = node.mount.type.realPath(node);
            var newPath = require('path').join(parent.mount.type.realPath(parent), to.slice(to.lastIndexOf('/') + 1));
            var info = disk.lstatSync(oldPath);
            if (info.isSymbolicLink()) {
                disk.symlinkSync(disk.readlinkSync(oldPath), newPath);
            } else if (info.isFile()) {
                disk.linkSync(oldPath, newPath);
            } else {
                return 0;
            }
            FS.unlink(from);
            return 1;
        } catch (e) { return 0; }
    }, source.c_str(), destination.c_str()) != 0;
#elif defined(_WIN32)
    const DWORD attributes = ::GetFileAttributesA(source.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
        (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) &&
        ::MoveFileExA(source.c_str(), destination.c_str(), 0) != FALSE;
#else
    struct stat info = {};
    return ::lstat(source.c_str(), &info) == 0 && (S_ISREG(info.st_mode) || S_ISLNK(info.st_mode)) &&
        ::link(source.c_str(), destination.c_str()) == 0 && ::unlink(source.c_str()) == 0;
#endif
}

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
bool CSystem::syncParentDirectory(const std::string& path) try
{
    if (path.empty() || path.find('\0') != std::string::npos)
    {
        return false;
    }
    const size_t slash = path.rfind('/');
    const std::string parent = slash == std::string::npos ? "." : path.substr(0, slash + 1);
    const int fd = open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
    {
        return false;
    }
    int result;
    do
    {
        result = fsync(fd);
    } while (result < 0 && errno == EINTR);
    const int failure = result < 0 ? errno : 0;
    close(fd);
    if (failure != 0) { errno = failure; }
    return result == 0;
}
catch (const std::bad_alloc&)
{
    errno = ENOMEM;
    return false;
}
#endif

uint32_t CSystem::GetTickCount()
{
#ifdef _MSC_VER
    return ::GetTickCount();
#elif defined(__unix__) || defined(__APPLE__)
    struct timespec ts = {};
    if (::clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
    {
        return 0;
    }
    return static_cast<uint32_t>(static_cast<uint64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000);
#endif
}

std::chrono::high_resolution_clock::time_point CSystem::GetHighTickCount()
{
    return std::chrono::high_resolution_clock::now();
}

int32_t CSystem::GetHighTickCountMilliRunTime(const std::chrono::high_resolution_clock::time_point& beginTime)
{
    return (int32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - beginTime).count();
}

int32_t CSystem::GetHighTickCountMicroRunTime(const std::chrono::high_resolution_clock::time_point& beginTime)
{
    return (int32_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::high_resolution_clock::now() - beginTime).count();
}

int64_t CSystem::GetHighTickCountNanoRunTime(const std::chrono::high_resolution_clock::time_point& beginTime)
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::high_resolution_clock::now() - beginTime).count();
}

int32_t CSystem::GetMilliRunTime(const std::chrono::high_resolution_clock::time_point& endTime, const std::chrono::high_resolution_clock::time_point& beginTime)
{
    return (int32_t)std::chrono::duration_cast<std::chrono::milliseconds>(endTime - beginTime).count();
}

int32_t CSystem::GetMicroRunTime(const std::chrono::high_resolution_clock::time_point& endTime, const std::chrono::high_resolution_clock::time_point& beginTime)
{
    return (int32_t)std::chrono::duration_cast<std::chrono::microseconds>(endTime - beginTime).count();
}

int64_t CSystem::GetNanoRunTime(const std::chrono::high_resolution_clock::time_point& endTime, const std::chrono::high_resolution_clock::time_point& beginTime)
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(endTime - beginTime).count();
}

#if CSYSTEM_HAS_NATIVE_API
std::string CSystem::getComputerName()
{
    char computerName[256] = {};
#ifdef _WIN32
    DWORD length = 256;
    GetComputerNameA(computerName, &length);
#elif defined(__unix__) || defined(__APPLE__)
    if (::gethostname(computerName, sizeof(computerName)) != 0 || computerName[sizeof(computerName) - 1] != '\0')
    {
        return "";
    }
#endif
    return computerName;
}

std::string CSystem::GetCurrentDllPath()
{
#ifdef _WIN32
    HMODULE module = nullptr;
    if (!::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR>(&CSystem::GetCurrentDllPath), &module))
    {
        return "";
    }
    char path[32768];
    const DWORD size = ::GetModuleFileNameA(module, path, sizeof(path));
    const std::string modulePath = size > 0 && size < sizeof(path) ? std::string(path, size) : "";
    return modulePath.substr(0, nativeFileNameOffset(modulePath));
#else
    Dl_info info = {};
    if (::dladdr(reinterpret_cast<const void*>(&CSystem::GetCurrentDllPath), &info) == 0 || info.dli_fname == nullptr)
    {
        return "";
    }
    const std::string path(info.dli_fname);
    return path.substr(0, path.rfind('/') + 1);
#endif
}

std::string CSystem::currentExecutablePathUtf8()
{
#ifdef _WIN32
    std::vector<wchar_t> path(32768, 0);
    const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    return size == 0 || size >= path.size() ? std::string() : widePathToUtf8(std::wstring(path.data(), size));
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (size == 0 || size > 65536)
    {
        return std::string();
    }
    std::vector<char> path(size, 0);
    if (_NSGetExecutablePath(path.data(), &size) != 0)
    {
        return std::string();
    }
    return canonicalPathUtf8(path.data());
#elif defined(__unix__)
    std::vector<char> path(65536, 0);
    const ssize_t size = readlink("/proc/self/exe", path.data(), path.size() - 1);
    return size <= 0 || static_cast<size_t>(size) >= path.size() - 1 ? std::string() : std::string(path.data(), static_cast<size_t>(size));
#else
    return std::string();
#endif
}

#ifdef _WIN32
size_t CSystem::nativeCharacterSize(const std::string& path, size_t offset)
{
    const BYTE byte = static_cast<BYTE>(path[offset]);
    return byte >= 0x80 && offset + 1 < path.size() && ::IsDBCSLeadByteEx(CP_ACP, byte) ? 2 : 1;
}
#endif

size_t CSystem::nativeFileNameOffset(const std::string& path, size_t* trimmedEnd)
{
    size_t start = 0, lastStart = 0, end = 0;
    for (size_t i = 0; i < path.size();)
    {
#ifdef _WIN32
        const size_t next = i + nativeCharacterSize(path, i);
        const bool separator = path[i] == '/' || path[i] == '\\';
#else
        const size_t next = i + 1;
        const bool separator = path[i] == '/';
#endif
        if (separator)
        {
            start = next;
        }
        else
        {
            lastStart = start;
            end = next;
        }
        i = next;
    }
    if (trimmedEnd != nullptr)
    {
        *trimmedEnd = end;
        return lastStart;
    }
    return start;
}

std::string CSystem::nativeChildPath(const std::string& directory, const std::string& name)
{
    if (directory.empty() || name.empty())
    {
        return directory.empty() ? name : directory;
    }
    bool separated = directory.back() == '/';
#ifdef _WIN32
    separated = separated || (directory.back() == '\\' && nativeFileNameOffset(directory) == directory.size());
#endif
    return separated ? directory + name : directory + "/" + name;
}

void CSystem::lowerNativeName(std::string& name)
{
#ifdef _WIN32
    for (size_t i = 0; i < name.size(); i += nativeCharacterSize(name, i))
    {
        if (name[i] >= 'A' && name[i] <= 'Z')
        {
            name[i] = static_cast<char>(name[i] - 'A' + 'a');
        }
    }
#else
    for (char& byte : name)
    {
        byte = static_cast<char>(std::tolower(static_cast<unsigned char>(byte)));
    }
#endif
}

std::string CSystem::executablePathPart(int32_t flag)
{
#ifdef _WIN32
    char buffer[32768];
    const DWORD size = ::GetModuleFileNameA(nullptr, buffer, sizeof(buffer));
    const std::string path = size > 0 && size < sizeof(buffer) ? std::string(buffer, size) : "";
#else
    const std::string path = currentExecutablePathUtf8();
#endif
    const size_t start = nativeFileNameOffset(path);
    if (flag == 4)
    {
        return path.substr(0, start);
    }
    const size_t dot = path.rfind('.');
    return path.substr(start, flag == 3 && dot != std::string::npos && dot >= start ? dot - start : std::string::npos);
}

std::string CSystem::GetCurrentExePath()
{
    return executablePathPart(4);
}

std::string CSystem::GetCurrentExeName()
{
    return executablePathPart(3);
}

std::string CSystem::GetCurrentExeFullName()
{
    return executablePathPart(1);
}

std::string CSystem::GetSystemTempPath()
{
#ifdef _WIN32
    char szPath[MAX_PATH] = {};
    if (::SHGetFolderPathA(NULL, CSIDL_APPDATA, NULL, 0, szPath) < 0)
    {
        return "";
    }
    return std::string(szPath) + "\\";
#elif defined(__unix__) || defined(__APPLE__)
    const char* directory = std::getenv("TMPDIR");
    return directory && *directory ? std::string(directory) + (directory[std::strlen(directory) - 1] == '/' ? "" : "/") : "/tmp/";
#endif
}
#endif // CSYSTEM_NATIVE_API

std::string CSystem::parentDirectoryUtf8(const std::string& path)
{
#ifdef _WIN32
    const size_t separator = path.find_last_of("/\\");
#else
    const size_t separator = path.rfind('/');
#endif
    return separator == std::string::npos ? std::string() : path.substr(0, separator + 1);
}

std::string CSystem::joinPath(const std::string& directory, const std::string& name)
{
    if (directory.empty())
    {
        return name;
    }
    if (name.empty())
    {
        return directory;
    }
    const char last = directory[directory.size() - 1];
    const bool separator = last != '/' && last != '\\';
    std::string result;
    result.reserve(directory.size() + name.size() + (separator ? 1 : 0));
    result.append(directory);
    if (separator)
    {
        result.push_back('/');
    }
    result.append(name);
    return result;
}

#if CSYSTEM_HAS_NATIVE_API
std::string CSystem::canonicalPath(const std::string& path, bool requireExisting)
{
    if (path.empty() || path.find('\0') != std::string::npos)
    {
        return "";
    }
#ifdef _WIN32
    std::string result;
    if (requireExisting)
    {
        HANDLE handle = CreateFileA(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
        {
            return "";
        }
        std::unique_ptr<void, decltype(&::CloseHandle)> handleGuard(handle, &::CloseHandle);
        const DWORD required = GetFinalPathNameByHandleA(handle, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (required > 0)
        {
            std::vector<char> buffer(static_cast<size_t>(required) + 1, '\0');
            const DWORD written = GetFinalPathNameByHandleA(handle, &buffer[0], static_cast<DWORD>(buffer.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
            if (written > 0 && written < buffer.size())
            {
                result.assign(&buffer[0], written);
            }
        }
        if (result.compare(0, 8, "\\\\?\\UNC\\") == 0)
        {
            result = "\\\\" + result.substr(8);
        }
        else if (result.compare(0, 4, "\\\\?\\") == 0)
        {
            result.erase(0, 4);
        }
    }
    else
    {
        result = absolutePath(path);
    }
    std::replace(result.begin(), result.end(), '/', '\\');
    lowerNativeName(result);
    if (result.size() > 3 && result.back() == '\\')
    {
        size_t end = 0;
        nativeFileNameOffset(result, &end);
        result.resize(end < 3 ? 3 : end);
    }
    return result;
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    char buffer[PATH_MAX] = {};
    if (requireExisting)
    {
        return realpath(path.c_str(), buffer) == nullptr ? "" : std::string(buffer);
    }
    if (path[0] != '/' && getcwd(buffer, sizeof(buffer)) == nullptr)
    {
        return "";
    }
    const std::string absolute = path[0] == '/' ? path : std::string(buffer) + "/" + path;
    std::vector<std::string> parts;
    size_t begin = 0;
    while (begin < absolute.size())
    {
        const size_t slash = absolute.find('/', begin);
        const std::string part = absolute.substr(begin, slash == std::string::npos ? std::string::npos : slash - begin);
        if (part == "..")
        {
            if (!parts.empty())
            {
                parts.pop_back();
            }
        }
        else if (!part.empty() && part != ".")
        {
            parts.push_back(part);
        }
        if (slash == std::string::npos)
        {
            break;
        }
        begin = slash + 1;
    }
    std::string result;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        result += "/" + parts[i];
    }
    return result.empty() ? "/" : result;
#else
    return "";
#endif
}

bool CSystem::isPathWithin(const std::string& path, const std::string& directory, bool requireExisting)
{
    const std::string normalized = canonicalPath(path, requireExisting);
    std::string root = canonicalPath(directory, true);
    if (root.empty())
    {
        root = canonicalPath(directory, false);
    }
    if (normalized.empty() || root.empty())
    {
        return false;
    }
#ifdef _WIN32
    const char separator = '\\';
#else
    const char separator = '/';
#endif
    if (root.back() != separator || nativeFileNameOffset(root) != root.size())
    {
        root += separator;
    }
    return normalized.size() > root.size() && normalized.compare(0, root.size(), root) == 0;
}

bool CSystem::migrateDirectory(const std::string& source, const std::string& destination, std::string& errorText)
{
    const std::string from = canonicalPath(source, false), to = canonicalPath(destination, false);
    if (from.empty() || to.empty() || from == to || isPathWithin(from, to, false) || isPathWithin(to, from, false))
    {
        errorText = "Invalid or overlapping migration roots";
        return false;
    }
    if (!DirOrFileExist(source))
    {
#ifdef _WIN32
        const DWORD attributes = ::GetFileAttributesA(source.c_str());
        const DWORD error = ::GetLastError();
        if (attributes == INVALID_FILE_ATTRIBUTES && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND))
#else
        struct stat info = {};
        if (::lstat(source.c_str(), &info) != 0 && errno == ENOENT)
#endif
        {
            errorText.clear();
            return true;
        }
        errorText = "Cannot inspect migration source";
        return false;
    }
    if (!plainDirectory(source) ||
        (DirOrFileExist(destination) && !plainDirectory(destination)))
    {
        errorText = "Migration root is not a plain directory";
        return false;
    }
    // 从目标最近的已存在父目录解析真实位置，避免经过目录别名后把目标建在源树内。
    const std::string realSource = canonicalPath(source);
    std::string ancestor = destination;
    std::string tail;
    while (!DirOrFileExist(ancestor))
    {
        size_t end = 0;
        const size_t start = nativeFileNameOffset(ancestor, &end);
        if (end == 0)
        {
            errorText = "Cannot resolve migration destination";
            return false;
        }
        const std::string component = ancestor.substr(start, end - start);
        if (component == ".." || (start == 0 && ancestor == "."))
        {
            errorText = "Cannot resolve migration destination parent";
            return false;
        }
        if (component != ".")
        {
            tail = "/" + component + tail;
        }
        ancestor = start == 0 ? "." : ancestor.substr(0, start);
    }
    const std::string realAncestor = canonicalPath(ancestor);
    const std::string realTarget = realAncestor.empty() ? "" : canonicalPath(realAncestor + tail, false);
    if (realSource.empty() || realTarget.empty() || realSource == realTarget ||
        isPathWithin(realTarget, realSource, false) || isPathWithin(realSource, realTarget, false))
    {
        errorText = "Unresolved or overlapping migration directories";
        return false;
    }
#ifdef _WIN32
    const bool completed = migrateTree(source, destination, errorText);
#else
    const bool completed = migrateTree(source, realTarget, errorText);
#endif
    // 所有路径读取已完成，允许调用方复用路径字符串接收错误信息。
    if (completed)
    {
        errorText.clear();
    }
    return completed;
}

bool CSystem::createDirectories(const std::string& path)
{
#ifdef _WIN32
    const std::string target = canonicalPath(path, false);
    if (target.empty())
    {
        return false;
    }
    if (DirOrFileExist(target))
    {
        return plainDirectory(target);
    }
    const size_t start = nativeFileNameOffset(target);
    if (start > 1 && (start == target.size() || !createDirectories(target.substr(0, start))))
    {
        return false;
    }
    // 另一创建者可能已完成 mkdir，只在最后检查到普通目录时接受 EEXIST。
    return (CreateDir(target) || errno == EEXIST) && plainDirectory(target);
#else
    if (path.empty() || path.find('\0') != std::string::npos) { errno = EINVAL; return false; }
    std::string target = absolutePath(path);
    if (target.empty()) { return false; }
    while (target.size() > 1 && target.back() == '/') { target.pop_back(); }
    if (plainDirectory(target)) { return true; }
    if (errno != ENOENT) { return false; }
    // 将原路径交给内核处理，符号链接后的 .. 不能事先按文字消折。
    std::string previous("/");
    size_t begin = target.find_first_not_of('/');
    while (begin != std::string::npos)
    {
        const size_t end = target.find('/', begin);
        const std::string prefix = target.substr(0, end);
        struct stat information = {};
        if (::lstat(prefix.c_str(), &information) != 0)
        {
            if (errno != ENOENT || !plainDirectory(previous)) { return false; }
            if (!CreateDir(prefix) && errno != EEXIST) { return false; }
        }
        if (end == std::string::npos) { break; }
        previous = prefix;
        begin = target.find_first_not_of('/', end);
    }
    return plainDirectory(target);
#endif
}
#endif // CSYSTEM_NATIVE_API

std::string CSystem::ensureFileExtension(const std::string& path, const std::string& extension)
{
    if (path.empty() || extension.empty())
    {
        return path;
    }
    bool matches = path.size() >= extension.size();
    const size_t offset = matches ? path.size() - extension.size() : 0;
    for (size_t index = 0; matches && index < extension.size(); ++index)
    {
        const char left = path[offset + index];
        const char right = extension[index];
        const char foldedLeft = left >= 'A' && left <= 'Z' ? static_cast<char>(left + ('a' - 'A')) : left;
        const char foldedRight = right >= 'A' && right <= 'Z' ? static_cast<char>(right + ('a' - 'A')) : right;
        matches = foldedLeft == foldedRight;
    }
    return (matches ? path.substr(0, offset) : path) + extension;
}

std::string CSystem::GetName(const std::string& path, int32_t flag)
{
    if (flag < 1 || flag > 4)
    {
        return std::string();
    }
    size_t start = path.size();
    size_t dot = std::string::npos;
    while (start > 0)
    {
        const char ch = path[start - 1];
        if (ch == '/' || ch == '\\')
        {
            break;
        }
        --start;
        if (ch == '.' && dot == std::string::npos)
        {
            dot = start;
        }
    }
    if (flag == 1)
    {
        return std::string(path.data() + start, path.size() - start);
    }
    if (flag == 4)
    {
        return std::string(path.data(), start);
    }
    if (flag == 2)
    {
        return dot == std::string::npos ? std::string() : std::string(path.data() + dot + 1, path.size() - dot - 1);
    }
    return std::string(path.data() + start, (dot == std::string::npos ? path.size() : dot) - start);
}

#if CSYSTEM_HAS_NATIVE_API
bool CSystem::deleteFile(const char* path)
{
    return deleteFile(path, nullptr);
}

bool CSystem::deleteFile(const char* path, uint32_t* error)
{
    if (error) { *error = 0; }
    if (path == nullptr || path[0] == '\0')
    {
        return systemFileFailure(error, EINVAL);
    }
    return ::remove(path) == 0 || systemFileFailure(error, errno);
}

FILE* CSystem::openBinaryOutputFile(const std::wstring& path, std::string* errorText)
{
    setSystemError(errorText, "");
    if (path.empty() || path.find(L'\0') != std::wstring::npos)
    {
        setSystemError(errorText, "invalid file path");
        return nullptr;
    }

#ifdef _WIN32
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"wb") != 0 || file == nullptr)
    {
        setSystemError(errorText, "open binary output file failed");
        return nullptr;
    }
    return file;
#elif defined(__unix__) || defined(__APPLE__)
    std::string utf8Path = widePathToUtf8(path);
    if (utf8Path.empty())
    {
        setSystemError(errorText, "convert file path to utf8 failed");
        return nullptr;
    }

    FILE* file = fopen(utf8Path.c_str(), "wb");
    if (file == nullptr)
    {
        setSystemError(errorText, "open binary output file failed");
        return nullptr;
    }
    return file;
#else
    setSystemError(errorText, "unsupported platform");
    return nullptr;
#endif
}

bool CSystem::readBinaryFile(const std::wstring& path, size_t maximumBytes, std::vector<uint8_t>& data)
{
    if (path.empty() || path.find(L'\0') != std::wstring::npos)
    {
        return false;
    }
#ifdef _WIN32
    FILE* opened = _wfopen(path.c_str(), L"rb");
#elif defined(__unix__) || defined(__APPLE__)
    const std::string utf8Path = widePathToUtf8(path);
    FILE* opened = utf8Path.empty() ? nullptr : fopen(utf8Path.c_str(), "rb");
#else
    FILE* opened = nullptr;
#endif
    std::unique_ptr<FILE, int (*)(FILE*)> file(opened, &fclose);
    if (!file)
    {
        return false;
    }
    std::vector<uint8_t> result;
    uint8_t buffer[16384];
    for (;;)
    {
        const size_t read = fread(buffer, 1, sizeof(buffer), file.get());
        if (read > maximumBytes - result.size())
        {
            return false;
        }
        result.insert(result.end(), buffer, buffer + read);
        if (read < sizeof(buffer))
        {
            if (ferror(file.get()) || !feof(file.get()))
            {
                return false;
            }
            break;
        }
    }
    if (fclose(file.release()) != 0)
    {
        return false;
    }
    data.swap(result);
    return true;
}

FILE* CSystem::openPrivateBinaryOutputFile(const std::wstring& path, std::string* errorText)
{
    setSystemError(errorText, "");
    if (path.empty() || path.find(L'\0') != std::wstring::npos)
    {
        setSystemError(errorText, "invalid private file path");
        return nullptr;
    }
#ifdef _WIN32
    HANDLE tokenValue = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tokenValue))
    {
        setSystemError(errorText, "cannot query private file owner");
        return nullptr;
    }
    std::unique_ptr<void, decltype(&CloseHandle)> token(tokenValue, &CloseHandle);
    DWORD size = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    if (size == 0 || size > 65536)
    {
        setSystemError(errorText, "invalid private file owner");
        return nullptr;
    }
    std::vector<uint8_t> owner(size);
    if (!GetTokenInformation(token.get(), TokenUser, owner.data(), size, &size))
    {
        setSystemError(errorText, "cannot read private file owner");
        return nullptr;
    }
    LPWSTR sidValue = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(owner.data())->User.Sid, &sidValue))
    {
        setSystemError(errorText, "cannot encode private file owner");
        return nullptr;
    }
    std::unique_ptr<wchar_t, decltype(&LocalFree)> sid(sidValue, &LocalFree);
    const std::wstring permissions = L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;" + std::wstring(sid.get()) + L")";
    PSECURITY_DESCRIPTOR descriptorValue = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(permissions.c_str(), SDDL_REVISION_1, &descriptorValue, nullptr))
    {
        setSystemError(errorText, "cannot protect private file");
        return nullptr;
    }
    std::unique_ptr<void, decltype(&LocalFree)> descriptor(descriptorValue, &LocalFree);
    SECURITY_ATTRIBUTES attributes = {};
    attributes.nLength = sizeof(attributes);
    attributes.lpSecurityDescriptor = descriptor.get();
    HANDLE opened = CreateFileW(path.c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (opened == INVALID_HANDLE_VALUE)
    {
        setSystemError(errorText, "cannot exclusively create private file");
        return nullptr;
    }
    std::unique_ptr<void, decltype(&CloseHandle)> handle(opened, &CloseHandle);
    const int fileDescriptor = _open_osfhandle(reinterpret_cast<intptr_t>(handle.get()), _O_BINARY | _O_WRONLY | _O_NOINHERIT);
    if (fileDescriptor < 0)
    {
        handle.reset();
        DeleteFileW(path.c_str());
        setSystemError(errorText, "cannot attach private file handle");
        return nullptr;
    }
    handle.release();
    FILE* file = _fdopen(fileDescriptor, "wb");
    if (file == nullptr)
    {
        _close(fileDescriptor);
        DeleteFileW(path.c_str());
        setSystemError(errorText, "cannot open private file stream");
    }
    return file;
#elif defined(__unix__) || defined(__APPLE__)
    const std::string utf8 = widePathToUtf8(path);
    if (utf8.empty())
    {
        setSystemError(errorText, "convert private file path to utf8 failed");
        return nullptr;
    }
    int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    const int fileDescriptor = ::open(utf8.c_str(), flags, 0600);
    if (fileDescriptor < 0)
    {
        setSystemError(errorText, "cannot exclusively create private file");
        return nullptr;
    }
    FILE* file = ::fdopen(fileDescriptor, "wb");
    if (file == nullptr)
    {
        ::close(fileDescriptor);
        ::unlink(utf8.c_str());
        setSystemError(errorText, "cannot open private file stream");
    }
    return file;
#else
    setSystemError(errorText, "unsupported private file platform");
    return nullptr;
#endif
}

bool CSystem::flushBinaryOutputFile(FILE* file)
{
    if (file == nullptr || fflush(file) != 0)
    {
        return false;
    }
#ifdef _WIN32
    return _commit(_fileno(file)) == 0;
#elif defined(__unix__) || defined(__APPLE__)
    return ::fsync(::fileno(file)) == 0;
#else
    return false;
#endif
}

bool CSystem::installFileIfAbsent(const std::wstring& sourcePath, const std::wstring& destinationPath)
{
    return publishWideFile(sourcePath, destinationPath, false);
}

bool CSystem::plainFileUtf8(const std::string& path)
{
    uint64_t bytes = 0, stamp = 0;
    return fileStampUtf8(path, &bytes, &stamp);
}

bool CSystem::writeTextOutput(const char* text, FILE* stream,
    int (*writeText)(const char* value, FILE* output), int (*flushText)(FILE* output))
{
    if (text == nullptr || stream == nullptr || writeText == nullptr || flushText == nullptr)
    {
        return false;
    }
#ifndef _WIN32
    sigset_t pipes, previous, pending;
    if (sigemptyset(&pipes) != 0 || sigaddset(&pipes, SIGPIPE) != 0 ||
        pthread_sigmask(SIG_BLOCK, &pipes, &previous) != 0)
    {
        return false;
    }
    if (sigpending(&pending) != 0)
    {
        pthread_sigmask(SIG_SETMASK, &previous, nullptr);
        return false;
    }
    const bool alreadyPending = sigismember(&pending, SIGPIPE) == 1;
#endif
    const bool written = writeText(text, stream) >= 0 && flushText(stream) == 0;
#ifndef _WIN32
    if (!written && errno == EPIPE && !alreadyPending &&
        sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1)
    {
        // SIG_IGN 情况没有挂起信号；只有当前线程确实收到本次写出的 SIGPIPE 才等待。
        int received = 0;
        while (sigwait(&pipes, &received) == EINTR)
        {
        }
    }
    if (pthread_sigmask(SIG_SETMASK, &previous, nullptr) != 0)
    {
        return false;
    }
#endif
    return written;
}

bool CSystem::writeBinaryOutputFile(FILE* file, const void* data, size_t size)
{
    return file != nullptr && data != nullptr && fwrite(data, 1, size, file) == size;
}

bool CSystem::fileStampUtf8(const std::string& path, uint64_t* bytes, uint64_t* stamp)
{
    if (bytes != nullptr)
    {
        *bytes = 0;
    }
    if (stamp != nullptr)
    {
        *stamp = 0;
    }
    if (bytes == nullptr || stamp == nullptr || bytes == stamp || path.empty() || path.find('\0') != std::string::npos)
    {
        return false;
    }
#ifdef _WIN32
    const std::wstring wide = utf8PathToWide(path);
    WIN32_FILE_ATTRIBUTE_DATA info = {};
    if (wide.empty() || !GetFileAttributesExW(wide.c_str(), GetFileExInfoStandard, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
    {
        return false;
    }
    *bytes = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    *stamp = (static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) | info.ftLastWriteTime.dwLowDateTime;
    return true;
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    struct stat info;
    if (lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0)
    {
        return false;
    }
    *bytes = static_cast<uint64_t>(info.st_size);
#ifdef __APPLE__
    *stamp = static_cast<uint64_t>(info.st_mtimespec.tv_sec) * UINT64_C(1000000000) + info.st_mtimespec.tv_nsec;
#else
    *stamp = static_cast<uint64_t>(info.st_mtim.tv_sec) * UINT64_C(1000000000) + info.st_mtim.tv_nsec;
#endif
    return true;
#else
    return false;
#endif
}

bool CSystem::closeBinaryOutputFile(FILE* file)
{
    return file != nullptr && fclose(file) == 0;
}

bool CSystem::deleteFile(const std::wstring& path)
{
    return deleteFile(path, nullptr);
}

bool CSystem::deleteFile(const std::wstring& path, uint32_t* error)
{
    if (error) { *error = 0; }
    if (path.empty() || path.find(L'\0') != std::wstring::npos)
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_NAME);
#else
        return systemFileFailure(error, EINVAL);
#endif
    }

#ifdef _WIN32
    return ::DeleteFileW(path.c_str()) || systemFileFailure(error, GetLastError());
#elif defined(__unix__) || defined(__APPLE__)
    std::string utf8Path = widePathToUtf8(path);
    if (utf8Path.empty())
    {
        return systemFileFailure(error, EILSEQ);
    }
    return deleteFile(utf8Path.c_str(), error);
#else
    return systemFileFailure(error, ENOSYS);
#endif
}

bool CSystem::fileExists(const std::wstring& path)
{
    if (path.empty() || path.find(L'\0') != std::wstring::npos)
    {
        return false;
    }

#ifdef _WIN32
    DWORD attributes = ::GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
#elif defined(__unix__) || defined(__APPLE__)
    std::string utf8Path = widePathToUtf8(path);
    if (utf8Path.empty())
    {
        return false;
    }

    struct stat fileStat;
    if (::stat(utf8Path.c_str(), &fileStat) != 0)
    {
        return false;
    }
    return S_ISREG(fileStat.st_mode) ? true : false;
#else
    return false;
#endif
}

#if CSYSTEM_HAS_DESKTOP_API
std::string CSystem::inputString(const std::string& tip)
{
    printf("%s\n", tip.c_str());
    std::string result;
    char ch = 0;
    while (std::cin.get(ch))
    {
        if (ch == '\n')
        {
            break;
        }
        result += ch;
    }
    return result;
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

void CSystem::killProcess(int32_t pid)
{
    if (pid <= 0)
    {
        return;
    }
#ifdef _WIN32
    char command[256] = {};
    ::_snprintf(command, 256, "taskkill /f /pid %d", pid);
    ::WinExec(command, SW_HIDE);
#elif defined(__unix__) || defined(__APPLE__)
    ::kill(static_cast<pid_t>(pid), SIGKILL);
#endif
}

bool CSystem::rename(const std::string& oldPath, const std::string& newPath)
{
    return !oldPath.empty() && !newPath.empty() && oldPath.find('\0') == std::string::npos &&
        newPath.find('\0') == std::string::npos && ::rename(oldPath.c_str(), newPath.c_str()) == 0;
}

bool CSystem::replaceFile(const std::wstring& sourcePath, const std::wstring& destinationPath)
{
    return publishWideFile(sourcePath, destinationPath, true);
}

bool CSystem::publishWideFile(const std::wstring& sourcePath, const std::wstring& destinationPath, bool replace)
{
    if (sourcePath.empty() || destinationPath.empty() || sourcePath.find(L'\0') != std::wstring::npos ||
        destinationPath.find(L'\0') != std::wstring::npos)
    {
        return false;
    }
#ifdef _WIN32
    const DWORD attributes = ::GetFileAttributesW(sourcePath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0))
    {
        return false;
    }
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    return ::MoveFileExW(sourcePath.c_str(), destinationPath.c_str(), flags) != FALSE;
#else
    const std::string source = widePathToUtf8(sourcePath);
    const std::string destination = widePathToUtf8(destinationPath);
    if (source.empty() || destination.empty())
    {
        return false;
    }
    if (replace)
    {
        struct stat info = {};
        return ::lstat(source.c_str(), &info) == 0 && !S_ISDIR(info.st_mode) &&
            ::rename(source.c_str(), destination.c_str()) == 0;
    }
    // link 对已存在的目标和目录源均失败，不会改动源。目标安装后允许留下临时别名。
    if (::link(source.c_str(), destination.c_str()) != 0)
    {
        return false;
    }
    ::unlink(source.c_str());
    return true;
#endif
}

std::string CSystem::GetSysUserName()
{
#ifdef _WIN32
    DWORD size = 1024;
    char szName[1024] = {};
    return ::GetUserNameA(szName, &size) ? szName : "";
#elif defined(__unix__) || defined(__APPLE__)
    const uid_t user = ::getuid();
    struct passwd entry = {};
    struct passwd* found = nullptr;
    std::vector<char> buffer(1024);
    while (true)
    {
        const int status = ::getpwuid_r(user, &entry, buffer.data(), buffer.size(), &found);
        if (status == 0 && found != nullptr && entry.pw_name != nullptr)
        {
            return entry.pw_name;
        }
        if (status != ERANGE || buffer.size() > buffer.max_size() / 2)
        {
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
    std::string name;
#if !defined(__APPLE__) || !TARGET_OS_IPHONE
    if (SystemCommand("whoami", name) != 0)
    {
        return "";
    }
    if (!name.empty() && name.back() == '\n')
    {
        name.pop_back();
    }
#endif
    return name;
#endif
}

std::string CSystem::GetEnvironment(const char* name)
{
    if (name == nullptr || *name == '\0')
    {
        return "";
    }
#ifdef _WIN32
    // 独立 CRT 的环境副本可能已过期，直接读取进程环境；两次查询之间值可能增长。
    DWORD capacity = ::GetEnvironmentVariableA(name, nullptr, 0);
    while (capacity != 0)
    {
        std::string value(capacity, '\0');
        const DWORD length = ::GetEnvironmentVariableA(name, &value[0], capacity);
        if (length < capacity)
        {
            value.resize(length);
            return value;
        }
        capacity = length;
    }
    return "";
#else
    const char* value = std::getenv(name);
    return value == nullptr ? "" : value;
#endif
}

bool CSystem::CreateDir(const std::string& dir)
{
    if (dir.empty() || dir.find('\0') != std::string::npos) { return false; }
#ifdef _WIN32
    return _mkdir(dir.c_str()) == 0;
#elif defined(__unix__) || defined(__APPLE__)
    return mkdir(dir.c_str() ,S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH) == 0;
#endif
}

bool CSystem::DestroyDir(const std::string& dir)
{
    if (dir.empty() || dir.find('\0') != std::string::npos) { return false; }
#ifdef _WIN32
    return _rmdir(dir.c_str()) == 0;
#elif defined(__unix__) || defined(__APPLE__)
    return rmdir(dir.c_str()) == 0;
#endif
}

bool CSystem::DirOrFileExist(const std::string& dir)
{
    if (dir.empty() || dir.find('\0') != std::string::npos) { return false; }
#ifdef _WIN32
    return _access(dir.c_str(), 0) == 0;
#elif defined(__unix__) || defined(__APPLE__)
    return access(dir.c_str(), 0) == 0;
#endif
}

#if CSYSTEM_HAS_DESKTOP_API && !defined(_WIN32)
void CSystem::openDesktopPath(const std::string& program, const char* option, const std::string& path)
{
    // 在 fork 前完成 PATH 查找及字符串分配，子进程仅执行异步信号安全的系统调用。
    std::string executable = program;
    if (program.find('/') == std::string::npos)
    {
        const char* search = std::getenv("PATH");
        if (search == nullptr) { return; }
        std::string paths(search);
        size_t start = 0;
        for (;;)
        {
            const size_t end = paths.find(':', start);
            const std::string dir = paths.substr(start, end - start);
            executable = nativeChildPath(dir.empty() ? "." : dir, program);
            if (::access(executable.c_str(), X_OK) == 0) { break; }
            if (end == std::string::npos) { return; }
            start = end + 1;
        }
    }
    const char* binary = executable.c_str();
    char* argument = const_cast<char*>(path.c_str());
    char* args[] = {const_cast<char*>(binary), option == nullptr ? argument : const_cast<char*>(option),
        option == nullptr ? nullptr : argument, nullptr};
    const pid_t child = ::fork();
    if (child == 0)
    {
        if (::fork() == 0) { ::execv(binary, args); }
        ::_exit(0);
    }
    if (child > 0)
    {
        int status = 0;
        while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    }
}
#endif

#if CSYSTEM_HAS_DESKTOP_API
void CSystem::OpenFolder(const std::string& folder)
{
    if (folder.empty() || folder.find('\0') != std::string::npos) { return; }
#ifdef _WIN32
    ShellExecuteA(NULL, "open", folder.c_str(), NULL, NULL, SW_SHOWNORMAL);
#elif defined(__APPLE__)
    openDesktopPath("/usr/bin/open", nullptr, folder);
#else
    openDesktopPath("xdg-open", nullptr, folder);
#endif
}

void CSystem::OpenFolderAndSelectFile(const std::string& file)
{
    if (file.empty() || file.find('\0') != std::string::npos) { return; }
#ifdef _WIN32
    ShellExecuteA(NULL, "open", "Explorer.exe", ("/select,\"" + file + "\"").c_str(), NULL, SW_SHOWDEFAULT);
#elif defined(__APPLE__)
    openDesktopPath("/usr/bin/open", "-R", file);
#else
    openDesktopPath("nautilus", "--select", file);
#endif
}

void CSystem::OpenFile(const std::string& file)
{
    if (file.empty() || file.find('\0') != std::string::npos) { return; }
#ifdef _WIN32
    ShellExecuteA(NULL, "open", file.c_str(), NULL, NULL, SW_SHOWNORMAL);
#elif defined(__APPLE__)
    openDesktopPath("/usr/bin/open", nullptr, file);
#else
    // 兼容现有“程序名 路径”入口；已有文件（包括带空格的路径）总是交给默认程序。
    const size_t space = file.find(' ');
    if (space != std::string::npos && space > 0 && space + 1 < file.size() && ::access(file.c_str(), F_OK) != 0)
    {
        openDesktopPath(file.substr(0, space), nullptr, file.substr(space + 1));
    }
    else { openDesktopPath("xdg-open", nullptr, file); }
#endif
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

void CSystem::childProcessExit(int32_t exitCode)
{
#if defined(_MSC_VER) || defined(__unix__) || defined(__APPLE__)
    ::_exit(exitCode);
#else
    std::_Exit(exitCode);
#endif
}
#endif // CSYSTEM_NATIVE_API

std::string CSystem::timetToStr(time_t timet, bool isLocal)
{
    char buf[20] = {};
    tm timeInfo;
    memset(&timeInfo, 0, sizeof(timeInfo));
    if (isLocal)
    {
        // 转为本地时间
#ifdef _WIN32
        if (localtime_s(&timeInfo, &timet) != 0)
#elif defined(__unix__) || defined(__APPLE__)
        if (localtime_r(&timet, &timeInfo) == nullptr)
#endif
        {
            return "";
        }
    }
    else
    {
        // 转为UTC时间
#ifdef _WIN32
        if (gmtime_s(&timeInfo, &timet) != 0)
#elif defined(__unix__) || defined(__APPLE__)
        if (gmtime_r(&timet, &timeInfo) == nullptr)
#endif
        {
            return "";
        }
    }
    if (strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &timeInfo) == 0)
    {
        return "";
    }
    return buf;
}

#if CSYSTEM_HAS_NATIVE_API
std::string CSystem::commonFile(const std::string& name)
{
    const std::string root = GetEnvironment("XUEYELINGSHUANG");
    if (root.empty() || name.empty() || name.find('\0') != std::string::npos)
    {
        return "";
    }
    const std::string directory = nativeChildPath(root, "common");
    double highest = 0;
    std::string result;
    for (const std::string& path : findFilePath(directory, 3))
    {
#ifdef _WIN32
        std::string fileName = path.substr(nativeFileNameOffset(path));
        if (fileName.size() < 4 || ::_stricmp(fileName.c_str() + fileName.size() - 4, ".exe") != 0)
        {
            continue;
        }
        fileName.resize(fileName.size() - 4);
#else
        const std::string fileName = path.substr(path.rfind('/') + 1);
        if (std::count(fileName.begin(), fileName.end(), '.') != 1)
        {
            continue;
        }
#endif
        if (fileName.size() <= name.size() || fileName.compare(0, name.size(), name) != 0 ||
            fileName[name.size()] < '0' || fileName[name.size()] > '9')
        {
            continue;
        }
        // 仓库文件名以点表示小数；数值后的平台后缀不参与排序。
        std::istringstream version(fileName.substr(name.size()));
        version.imbue(std::locale::classic());
        double number = 0;
        if (version >> number && number > highest)
        {
            highest = number;
            result = path;
        }
    }
    return result;
}

std::string CSystem::readFile(const std::string& path)
{
    if (path.find('\0') != std::string::npos)
    {
        return "";
    }
    std::unique_ptr<FILE, int (*)(FILE*)> file(fopen(path.c_str(), "rb"), &fclose);
    if (!file)
    {
        return "";
    }
    // procfs 文件与管道不一定有可查询的长度。
    char buffer[16384];
    std::string result;
    size_t count = 0;
    while ((count = fread(buffer, 1, sizeof(buffer), file.get())) != 0)
    {
        result.append(buffer, count);
    }
    if (ferror(file.get()))
    {
        return "";
    }
    return result;
}

void CSystem::saveFile(const std::string& content, const std::string& path)
{
    if (path.find('\0') != std::string::npos) { return; }
    FILE* file = fopen(path.c_str(), "wb");
    if (file == nullptr)
    {
        return;
    }
    fwrite(content.c_str(), 1, content.size(), file);
    fflush(file);
    fclose(file);
}

std::vector<std::string> CSystem::findFilePath(const std::string& strPath,
    int32_t flag,
    const std::string& fileStr,
    const std::function<bool (const std::string&)>& EveryFilePath,
    std::vector<std::string>* unVisitPath)
{
    std::vector<std::string> result;
    // 根路径或筛选串可能借自上一轮未访问列表；交换后旧元素在本次遍历结束前保持有效。
    std::vector<std::string> previousPaths;
    if (unVisitPath != nullptr)
    {
        previousPaths.swap(*unVisitPath);
    }

    if (flag < 1 || flag > 3 || strPath.find('\0') != std::string::npos) { return result; }
    std::string dir = strPath;
    if (dir.empty())
    {
        dir = CSystem::GetCurrentExePath();
    }
    if (dir.empty())
    {
        return result;
    }
#ifdef _WIN32
    char level = '\\';
#elif defined(__unix__) || defined(__APPLE__)
    char level = '/';
#endif
    if (dir.back() != level || nativeFileNameOffset(dir) != dir.size())
    {
        dir.push_back(level);
    }
#ifdef _WIN32
    dir.push_back('*');

    _finddata_t fileDir;
#elif defined(__unix__) || defined(__APPLE__)
    struct dirent *pDirent = nullptr;
#endif

    std::vector<std::string> extensions;
    if (flag == 2)
    {
        std::string filter = fileStr;
        lowerNativeName(filter);
        split(extensions, filter, '.');
    }

    //用队列实现递归
    std::queue<std::string> queue_dir;
    queue_dir.push(std::move(dir));

    while (!queue_dir.empty())
    {
        std::string curDir = queue_dir.front();
        queue_dir.pop();
#ifdef _WIN32
        auto lfDir = _findfirst(curDir.c_str(), &fileDir);
#elif defined(__unix__) || defined(__APPLE__)
        DIR* pDir = opendir(curDir.c_str());
#endif

        //如果是-1表示该文件夹不可访问
#ifdef _WIN32
        if (lfDir == -1)
#elif defined(__unix__) || defined(__APPLE__)
        if (pDir == nullptr)
#endif
        {
            if (unVisitPath != nullptr)
            {
                curDir.pop_back();
                unVisitPath->emplace_back(curDir);
            }
            continue;
        }

#ifdef _WIN32
        auto closeSearch = [](intptr_t* handle) { ::_findclose(*handle); };
        std::unique_ptr<intptr_t, decltype(closeSearch)> search(&lfDir, closeSearch);
#else
        std::unique_ptr<DIR, int(*)(DIR*)> search(pDir, ::closedir);
#endif
#ifdef _WIN32
        do
#elif defined(__unix__) || defined(__APPLE__)
        while ((pDirent = readdir(pDir)) != 0)
#endif
        {
#ifdef _WIN32
            std::string strName = fileDir.name;
#elif defined(__unix__) || defined(__APPLE__)
            std::string strName = pDirent->d_name;
#endif
            //是目录，加入队列
#ifdef _WIN32
            if ((fileDir.attrib & _A_SUBDIR) != 0)
#elif defined(__unix__) || defined(__APPLE__)
            struct stat entryInfo = {};
            if (pDirent->d_type == DT_DIR || (pDirent->d_type == DT_UNKNOWN &&
                ::fstatat(::dirfd(pDir), strName.c_str(), &entryInfo, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(entryInfo.st_mode)))
#endif
            {
                //去掉当前目录和上一级目录
                if (strName == "." || strName == "..")
                {
                    continue;
                }
                //减去最后一个*号
                std::string tmpstr = curDir;
#ifdef _WIN32
                tmpstr.pop_back();
#endif
                tmpstr.append(strName);
#ifdef _WIN32
                const DWORD attributes = ::GetFileAttributesA(tmpstr.c_str());
                if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) { continue; }
#endif
                //把当前目录放到队列中以便下一次遍历
                tmpstr.push_back(level);
#ifdef _WIN32
                tmpstr.push_back('*');
#endif
                queue_dir.emplace(tmpstr);
                continue;
            }
            if (flag == 1 && strName != fileStr)
            {
                continue;
            }
            if (flag == 2)
            {
                // strName 已是系统返回的单个目录项，POSIX 允许反斜杠出现在扩展名中。
                const size_t dot = strName.rfind('.');
                std::string suffix = dot == std::string::npos ? std::string() : strName.substr(dot + 1);
                lowerNativeName(suffix);
                if (std::find(extensions.begin(), extensions.end(), suffix) == extensions.end())
                {
                    continue;
                }
            }
            std::string filename = curDir;
#ifdef _WIN32
            filename.pop_back();
#endif
            filename.append(strName);
            const bool stop = EveryFilePath && EveryFilePath(filename);
            result.push_back(std::move(filename));
            if (stop)
            {
                return result;
            }
#ifdef _WIN32
        } while (_findnext(lfDir, &fileDir) == 0);
#elif defined(__unix__) || defined(__APPLE__)
        }
#endif
    }
    return result;
}
#endif // CSYSTEM_NATIVE_API

bool CSystem::commandArguments(int32_t argc, char** argv, std::vector<std::string>& arguments)
{
#ifdef _WIN32
    if ((argc != 0 || argv != nullptr) && (argc < 1 || argc > 4096 || argv == nullptr))
#else
    if (argc < 1 || argc > 4096 || argv == nullptr)
#endif
    {
        return false;
    }
    std::vector<std::string> values;
#ifdef _WIN32
    int count = 0;
    std::unique_ptr<wchar_t*, HLOCAL (WINAPI *)(HLOCAL)> wide(
        CommandLineToArgvW(GetCommandLineW(), &count), &LocalFree);
    if (!wide || count < 1 || count > 4096)
    {
        return false;
    }
    for (int32_t index = 1; index < count; ++index)
    {
        const std::wstring text(wide.get()[index]);
        const std::string converted = widePathToUtf8(text);
        if (!text.empty() && converted.empty())
        {
            return false;
        }
        values.push_back(converted);
    }
#else
    for (int32_t index = 1; index < argc; ++index)
    {
        if (argv[index] == nullptr)
        {
            return false;
        }
        values.push_back(argv[index]);
    }
#endif
    arguments.swap(values);
    return true;
}

#if CSYSTEM_HAS_NATIVE_API
std::string CSystem::canonicalPathUtf8(const std::string& path, bool requireExisting)
{
    return canonicalPathUtf8(path, requireExisting, false);
}

std::string CSystem::canonicalPathUtf8(const std::string& path, bool requireExisting, bool preserveCase)
{
    if (path.empty() || path.size() > 4096 || path.find('\0') != std::string::npos)
    {
        return "";
    }
#ifdef _WIN32
    const std::wstring input = utf8PathToWide(path);
    if (input.empty())
    {
        return "";
    }
    std::vector<wchar_t> wide;
    DWORD count = 0;
    if (requireExisting)
    {
        // 先按调用者的真实拼写打开。GetFullPathNameW 会消去显式扩展路径文件名末尾的点。
        HANDLE file = CreateFileW(input.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            return "";
        }
        std::unique_ptr<void, decltype(&::CloseHandle)> handle(file, &::CloseHandle);
        const DWORD needed = GetFinalPathNameByHandleW(file, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (needed == 0 || needed > 32768)
        {
            return "";
        }
        wide.resize(needed + 1);
        count = GetFinalPathNameByHandleW(file, wide.data(), static_cast<DWORD>(wide.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (count == 0 || count >= wide.size())
        {
            return "";
        }
    }
    else
    {
        const DWORD needed = GetFullPathNameW(input.c_str(), 0, nullptr, nullptr);
        if (needed == 0 || needed > 32768) { return ""; }
        wide.resize(needed + 1);
        count = GetFullPathNameW(input.c_str(), static_cast<DWORD>(wide.size()), wide.data(), nullptr);
        if (count == 0 || count >= wide.size()) { return ""; }
    }
    std::wstring value(wide.data(), count);
    if (value.compare(0, 8, L"\\\\?\\UNC\\") == 0)
    {
        value = L"\\\\" + value.substr(8);
    }
    else if (value.compare(0, 4, L"\\\\?\\") == 0)
    {
        value.erase(0, 4);
    }
    std::string result = widePathToUtf8(value);
    for (char& byte : result)
    {
        if (byte == '\\')
        {
            byte = '/';
        }
        else if (!preserveCase && byte >= 'A' && byte <= 'Z')
        {
            byte = static_cast<char>(byte - 'A' + 'a');
        }
    }
    while (result.size() > 3 && result.back() == '/')
    {
        result.pop_back();
    }
    return result;
#else
    (void)preserveCase;
    return canonicalPath(path, requireExisting);
#endif
}

bool CSystem::hasFileNameUtf8(const char* path, size_t size)
{
    size_t leaf = size;
    while (leaf && path[leaf - 1] != '/'
#ifdef _WIN32
        && path[leaf - 1] != '\\'
#endif
    ) { --leaf; }
#ifdef _WIN32
    if (leaf == 0 && size >= 2 && path[1] == ':') { leaf = 2; }
#endif
    const size_t length = size - leaf;
    return length && !(length == 1 && path[leaf] == '.') &&
        !(length == 2 && path[leaf] == '.' && path[leaf + 1] == '.');
}

#ifdef _WIN32
std::string CSystem::windowsIoPathUtf8(const std::string& path, size_t& rootLength)
{
    rootLength = 0;
    const bool extended = path.compare(0, 4, "\\\\?\\") == 0;
    if (extended && (path.size() > 4096 || path.find('\0') != std::string::npos ||
        path.find('/') != std::string::npos || utf8PathToWide(path).empty())) { return ""; }
    // v120 调试库在分配失败时须分别清理规范化结果和目标字符串。
    std::string full;
    if (extended)
    {
        full = path;
    }
    else
    {
        full = canonicalPathUtf8(path, false, true);
    }
    if (full.empty()) { return ""; }
    const char separator = extended ? '\\' : '/';
    const bool unc = extended ? full.size() >= 8 && _strnicmp(full.c_str() + 4, "UNC\\", 4) == 0 :
        full.compare(0, 2, "//") == 0 && full.compare(0, 4, "//./") != 0;
    if (full.compare(0, 4, "//./") == 0) { rootLength = 4; return full; }
    // 共享根须包含服务器和共享名；其余根为盘符或扩展卷名，递归建目录不越过根。
    size_t begin = extended ? 4 : 0;
    if (unc) { begin += extended ? 4 : 2; }
    size_t end = full.find(separator, begin);
    if (unc && end != std::string::npos) { end = full.find(separator, end + 1); }
    rootLength = end == std::string::npos ? full.size() : end + 1;
    return full;
}

bool CSystem::checkWindowsDirectory(const std::wstring& path, bool followLinks, uint32_t* error)
{
    const DWORD flags = FILE_FLAG_BACKUP_SEMANTICS | (followLinks ? 0 : FILE_FLAG_OPEN_REPARSE_POINT);
    const HANDLE directory = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, flags, nullptr);
    if (directory == INVALID_HANDLE_VALUE)
    {
        return systemFileFailure(error, GetLastError());
    }
    std::unique_ptr<void, decltype(&::CloseHandle)> owner(directory, &::CloseHandle);
    BY_HANDLE_FILE_INFORMATION info = {};
    if (!GetFileInformationByHandle(directory, &info))
    {
        return systemFileFailure(error, GetLastError());
    }
    return ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (followLinks || !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))) ||
        systemFileFailure(error, ERROR_DIRECTORY);
}
#endif

std::string CSystem::resolveFilePathUtf8(const std::string& path, bool createParent, uint32_t* error)
{
    if (error) { *error = 0; }
    if (path.size() > 4096 || path.find('\0') != std::string::npos || !hasFileNameUtf8(path.c_str(), path.size()))
    {
#ifdef _WIN32
        systemFileFailure(error, ERROR_INVALID_NAME);
#else
        systemFileFailure(error, EINVAL);
#endif
        return "";
    }
#ifdef _WIN32
    size_t root = 0;
    const std::string result = windowsIoPathUtf8(path, root);
    if (result.size() <= root) { systemFileFailure(error, ERROR_INVALID_NAME); return ""; }
    // 根的分隔符属于路径本身，其他目录去掉末尾分隔符后再向系统核实类型。
    const std::string parent = result.substr(0, (std::max)(root, result.find_last_of("/\\")));
    if (createParent ? !createDirectoriesUtf8(parent, error) : !checkWindowsDirectory(utf8PathToWide(parent), true, error))
    {
        return "";
    }
    return result;
#else
    const std::string absolute = absolutePath(path);
    if (absolute.empty()) { systemFileFailure(error, errno); return ""; }
    const size_t leaf = nativeFileNameOffset(absolute);
    const std::string parent = absolute.substr(0, leaf);
    if (createParent && !createDirectoriesUtf8(parent, error)) { return ""; }
    // 父项末尾的分隔符要求 realpath 排除普通文件。末级原名不经过 realpath。
    const std::string resolved = canonicalPath(parent, true);
    if (resolved.empty()) { systemFileFailure(error, errno); return ""; }
    return nativeChildPath(resolved, absolute.substr(leaf));
#endif
}

bool CSystem::createDirectoriesUtf8(const std::string& path)
{
    return createDirectoriesUtf8(path, nullptr);
}

bool CSystem::createDirectoriesUtf8(const std::string& path, uint32_t* error)
{
    if (error) { *error = 0; }
#ifdef _WIN32
    size_t root = 0;
    std::string absolute = windowsIoPathUtf8(path, root);
    if (absolute.empty())
    {
        return systemFileFailure(error, ERROR_INVALID_NAME);
    }
    while (absolute.size() > root && (absolute.back() == '/' || absolute.back() == '\\')) { absolute.pop_back(); }
    const std::wstring wide = utf8PathToWide(absolute);
    const DWORD attributes = GetFileAttributesW(wide.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES)
    {
        return ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) ||
            systemFileFailure(error, ERROR_DIRECTORY);
    }
    const DWORD missing = GetLastError();
    if (absolute.size() <= root)
    {
        // GetFileAttributesW 可能拒绝直接查询 UNC 共享根，改用原路径的目录句柄核实属性。
        return checkWindowsDirectory(wide, false, error);
    }
    if (missing != ERROR_FILE_NOT_FOUND && missing != ERROR_PATH_NOT_FOUND) { return systemFileFailure(error, missing); }
    const std::string parent = absolute.substr(0, (std::max)(root, absolute.find_last_of("/\\")));
    if (!createDirectoriesUtf8(parent, error))
    {
        return false;
    }
    if (!CreateDirectoryW(wide.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
    {
        return systemFileFailure(error, GetLastError());
    }
    const DWORD created = GetFileAttributesW(wide.c_str());
    if (created == INVALID_FILE_ATTRIBUTES) { return systemFileFailure(error, GetLastError()); }
    return ((created & FILE_ATTRIBUTE_DIRECTORY) != 0 && (created & FILE_ATTRIBUTE_REPARSE_POINT) == 0) ||
        systemFileFailure(error, ERROR_DIRECTORY);
#else
    if (path.empty() || path.find('\0') != std::string::npos) { return systemFileFailure(error, EINVAL); }
    return createDirectories(path) || systemFileFailure(error, errno);
#endif
}

intptr_t CSystem::openFileHandle(const char* path, uint32_t mode, uint32_t* error)
{
    return openRegularFileHandle(path, mode, false, error);
}

intptr_t CSystem::openSnapshotReadHandle(const char* path, uint32_t* error)
{
    return openRegularFileHandle(path, 1, true, error);
}

intptr_t CSystem::openRegularFileHandle(const char* path, uint32_t mode, bool snapshotRead, uint32_t* error)
{
    if (error)
    {
        *error = 0;
    }
    if (!path || !*path || std::strlen(path) > 4096 || mode < 1 || mode > 3)
    {
#ifdef _WIN32
        systemFileFailure(error, ERROR_INVALID_PARAMETER);
#else
        systemFileFailure(error, EINVAL);
#endif
        return -1;
    }
    intptr_t handle = -1;
#ifdef _WIN32
    const std::wstring wide = utf8PathToWide(path);
    if (wide.empty())
    {
        systemFileFailure(error, ERROR_NO_UNICODE_TRANSLATION);
        return -1;
    }
    const HANDLE native = CreateFileW(wide.c_str(), mode == 1 ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE,
        mode == 1 ? FILE_SHARE_READ | (snapshotRead ? FILE_SHARE_DELETE : 0) : 0, nullptr, mode == 2 ? CREATE_NEW : OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (native == INVALID_HANDLE_VALUE)
    {
        systemFileFailure(error, GetLastError());
        return -1;
    }
    handle = reinterpret_cast<intptr_t>(native);
    // CREATE_NEW 不接管既有文件或重解析点，也不创建目录。磁盘文件已是新的普通空文件。
    // DOS 设备名也可能返回有效句柄，非磁盘或未确定类型仍走完整校验，保留系统诊断。
    if (mode == 2 && GetFileType(native) == FILE_TYPE_DISK) { return handle; }
#else
    (void)snapshotRead;
    // 在识别普通文件之前避免因误传 FIFO 而等待另一端；普通文件的按偏移读写不受此标志影响。
    handle = ::open(path, O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW | (mode == 1 ? O_RDONLY : O_RDWR) |
        (mode == 2 ? O_CREAT | O_EXCL : 0), 0600);
    if (handle < 0)
    {
        systemFileFailure(error, errno);
        return -1;
    }
    // O_CREAT | O_EXCL 成功就已创建普通空文件，无需在产生目录项后再次 fstat。
    if (mode == 2) { return handle; }
#endif
    if (!validateSystemFileHandle(handle, error))
    {
        closeFileHandle(&handle, nullptr);
        return -1;
    }
    return handle;
}

intptr_t CSystem::createObservedOutputFile(const char* path, uint32_t* error)
{
#ifdef _WIN32
    if (error)
    {
        *error = 0;
    }
    if (!path || !*path || std::strlen(path) > 4096)
    {
        systemFileFailure(error, ERROR_INVALID_PARAMETER);
        return -1;
    }
    const std::wstring wide = utf8PathToWide(path);
    if (wide.empty())
    {
        systemFileFailure(error, ERROR_NO_UNICODE_TRANSLATION);
        return -1;
    }
    const HANDLE native = CreateFileW(wide.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (native == INVALID_HANDLE_VALUE)
    {
        systemFileFailure(error, GetLastError());
        return -1;
    }
    intptr_t handle = reinterpret_cast<intptr_t>(native);
    // 与独占新建相同，磁盘新文件无需再读取可能失败的元数据；设备句柄仍须验证。
    if (GetFileType(native) != FILE_TYPE_DISK && !validateSystemFileHandle(handle, error))
    {
        closeFileHandle(&handle);
        return -1;
    }
    return handle;
#else
    return openFileHandle(path, 2, error);
#endif
}

intptr_t CSystem::duplicateFileHandle(intptr_t native, uint32_t* error)
{
    if (error)
    {
        *error = 0;
    }
    if (!isSystemFileHandle(native))
    {
#ifdef _WIN32
        systemFileFailure(error, ERROR_INVALID_PARAMETER);
#else
        systemFileFailure(error, EINVAL);
#endif
        return -1;
    }
    intptr_t handle = -1;
#ifdef _WIN32
    HANDLE value = INVALID_HANDLE_VALUE;
    if (!DuplicateHandle(GetCurrentProcess(), reinterpret_cast<HANDLE>(native), GetCurrentProcess(), &value, 0, FALSE, DUPLICATE_SAME_ACCESS))
    { systemFileFailure(error, GetLastError()); return -1; }
    handle = reinterpret_cast<intptr_t>(value);
#else
    handle = fcntl(static_cast<int>(native), F_DUPFD_CLOEXEC, 0);
    if (handle < 0)
    {
        systemFileFailure(error, errno);
        return -1;
    }
#endif
    if (!validateSystemFileHandle(handle, error))
    {
        closeFileHandle(&handle, nullptr);
        return -1;
    }
    return handle;
}

#ifdef _WIN32
DWORD CSystem::transferFileAt(HANDLE file, uint64_t offset, uint8_t* output, const uint8_t* input, uint32_t size, uint32_t& transferred)
{
    transferred = 0;
    // 沿用同步句柄的定位语义，包括空请求和拒绝不可定位的句柄。
    LARGE_INTEGER position;
    position.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file, position, nullptr, FILE_BEGIN))
    {
        return GetLastError();
    }
    if (size == 0)
    {
        return ERROR_SUCCESS;
    }
    std::unique_ptr<void, decltype(&::CloseHandle)> event(CreateEventW(nullptr, TRUE, FALSE, nullptr), &::CloseHandle);
    if (!event)
    {
        return GetLastError();
    }
    while (transferred < size)
    {
        OVERLAPPED operation = {};
        const uint64_t start = offset + transferred;
        operation.Offset = static_cast<DWORD>(start);
        operation.OffsetHigh = static_cast<DWORD>(start >> 32);
        // 低位屏蔽本次操作的完成端口投递。调用返回后，宿主不会收到指向栈对象的完成包。
        operation.hEvent = reinterpret_cast<HANDLE>(reinterpret_cast<ULONG_PTR>(event.get()) | 1);
        DWORD count = 0;
        const BOOL completed = input ? WriteFile(file, input + transferred, size - transferred, &count, &operation) :
            ReadFile(file, output + transferred, size - transferred, &count, &operation);
        DWORD status = completed ? ERROR_SUCCESS : GetLastError();
        if (status == ERROR_SUCCESS || status == ERROR_IO_PENDING)
        {
            status = GetOverlappedResult(file, &operation, &count, TRUE) ? ERROR_SUCCESS : GetLastError();
        }
        if (!input && status == ERROR_HANDLE_EOF)
        {
            break;
        }
        if (status != ERROR_SUCCESS)
        {
            return status;
        }
        if (count == 0)
        {
            return input ? ERROR_WRITE_FAULT : ERROR_SUCCESS;
        }
        transferred += count;
    }
    return ERROR_SUCCESS;
}
#endif

bool CSystem::readFileHandle(intptr_t handle, uint64_t offset, uint8_t* output, uint32_t capacity, uint32_t* received, uint32_t* error)
{
    if (received)
    {
        *received = 0;
    }
    if (received != nullptr && received == error)
    {
        // 两个输出共用存储时保留零字节结果，且不移动文件位置或写入读取缓冲区。
        return false;
    }
    if (error)
    {
        *error = 0;
    }
    if (!isSystemFileHandle(handle))
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_HANDLE);
#else
        return systemFileFailure(error, EBADF);
#endif
    }
    if (received == nullptr || (capacity != 0 && output == nullptr) || capacity > 16777216 ||
        offset > static_cast<uint64_t>(INT64_MAX) - capacity)
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_PARAMETER);
#else
        return systemFileFailure(error, EINVAL);
#endif
    }
    uint32_t used = 0;
#ifdef _WIN32
    const DWORD status = transferFileAt(reinterpret_cast<HANDLE>(handle), offset, output, nullptr, capacity, used);
    if (status != ERROR_SUCCESS)
    {
        return systemFileFailure(error, status);
    }
#else
    uint32_t interrupted = 0;
    while (used < capacity)
    {
        const ssize_t count = pread(static_cast<int>(handle), output + used, capacity - used, static_cast<off_t>(offset + used));
        if (count < 0)
        {
            if (errno == EINTR && ++interrupted <= 16)
            {
                continue;
            }
            return systemFileFailure(error, errno);
        }
        if (count == 0)
        {
            break;
        }
        used += static_cast<uint32_t>(count);
    }
#endif
    *received = used;
    return true;
}

bool CSystem::writeFileHandle(intptr_t handle, uint64_t offset, const uint8_t* input, uint32_t size, uint32_t* error)
{
    if (error)
    {
        *error = 0;
    }
    if (!isSystemFileHandle(handle))
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_HANDLE);
#else
        return systemFileFailure(error, EBADF);
#endif
    }
    if ((size != 0 && input == nullptr) || size > 16777216 || offset > static_cast<uint64_t>(INT64_MAX) - size)
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_PARAMETER);
#else
        return systemFileFailure(error, EINVAL);
#endif
    }
    uint32_t used = 0;
#ifdef _WIN32
    const DWORD status = transferFileAt(reinterpret_cast<HANDLE>(handle), offset, nullptr, input, size, used);
    if (status != ERROR_SUCCESS)
    {
        return systemFileFailure(error, status);
    }
#else
    uint32_t interrupted = 0;
    while (used < size)
    {
        const ssize_t count = pwrite(static_cast<int>(handle), input + used, size - used, static_cast<off_t>(offset + used));
        if (count < 0)
        {
            if (errno == EINTR && ++interrupted <= 16)
            {
                continue;
            }
            return systemFileFailure(error, errno);
        }
        if (count == 0)
        {
            return systemFileFailure(error, EIO);
        }
        used += static_cast<uint32_t>(count);
    }
#endif
    return true;
}

bool CSystem::flushFileHandle(intptr_t handle, uint32_t* error)
{
    if (error)
    {
        *error = 0;
    }
    if (!isSystemFileHandle(handle))
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_HANDLE);
#else
        return systemFileFailure(error, EBADF);
#endif
    }
#ifdef _WIN32
    if (!FlushFileBuffers(reinterpret_cast<HANDLE>(handle)))
    {
        return systemFileFailure(error, GetLastError());
    }
#else
    if (fsync(static_cast<int>(handle)) != 0)
    {
        return systemFileFailure(error, errno);
    }
#endif
    return true;
}

bool CSystem::fileHandleSize(intptr_t handle, uint64_t* bytes, uint32_t* error)
{
    if (bytes)
    {
        *bytes = 0;
    }
    if (error)
    {
        *error = 0;
    }
    if (!isSystemFileHandle(handle))
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_HANDLE);
#else
        return systemFileFailure(error, EBADF);
#endif
    }
    if (bytes == nullptr)
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_PARAMETER);
#else
        return systemFileFailure(error, EINVAL);
#endif
    }
#ifdef _WIN32
    LARGE_INTEGER count;
    if (!GetFileSizeEx(reinterpret_cast<HANDLE>(handle), &count))
    {
        return systemFileFailure(error, GetLastError());
    }
    if (count.QuadPart < 0)
    {
        return systemFileFailure(error, ERROR_INVALID_DATA);
    }
    *bytes = static_cast<uint64_t>(count.QuadPart);
#else
    struct stat information = {};
    if (fstat(static_cast<int>(handle), &information) != 0)
    {
        return systemFileFailure(error, errno);
    }
    if (information.st_size < 0)
    {
        return systemFileFailure(error, EINVAL);
    }
    *bytes = static_cast<uint64_t>(information.st_size);
#endif
    return true;
}

bool CSystem::resizeFileHandle(intptr_t handle, uint64_t bytes, uint32_t* error)
{
    if (error)
    {
        *error = 0;
    }
    if (!isSystemFileHandle(handle))
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_HANDLE);
#else
        return systemFileFailure(error, EBADF);
#endif
    }
    if (bytes > INT64_MAX)
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_PARAMETER);
#else
        return systemFileFailure(error, EINVAL);
#endif
    }
#ifdef _WIN32
    LARGE_INTEGER position;
    position.QuadPart = static_cast<LONGLONG>(bytes);
    if (!SetFilePointerEx(reinterpret_cast<HANDLE>(handle), position, nullptr, FILE_BEGIN) || !SetEndOfFile(reinterpret_cast<HANDLE>(handle)))
    {
        return systemFileFailure(error, GetLastError());
    }
#else
    if (ftruncate(static_cast<int>(handle), static_cast<off_t>(bytes)) != 0)
    {
        return systemFileFailure(error, errno);
    }
#endif
    return true;
}

bool CSystem::closeFileHandle(intptr_t* handle, uint32_t* error)
{
    if (error)
    {
        *error = 0;
    }
    if (!handle)
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_PARAMETER);
#else
        return systemFileFailure(error, EINVAL);
#endif
    }
    if (*handle == -1)
    {
        return true;
    }
    const intptr_t value = *handle;
    *handle = -1;
    if (!isSystemFileHandle(value))
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_HANDLE);
#else
        return systemFileFailure(error, EBADF);
#endif
    }
#ifdef _WIN32
    if (!CloseHandle(reinterpret_cast<HANDLE>(value)))
    {
        return systemFileFailure(error, GetLastError());
    }
#else
    if (::close(static_cast<int>(value)) != 0)
    {
        return systemFileFailure(error, errno);
    }
#endif
    return true;
}

bool CSystem::publishFileUtf8(const char* source, const char* destination, bool replace)
{
    return publishFileUtf8(source, destination, replace, nullptr);
}

bool CSystem::publishFileUtf8(const char* source, const char* destination, bool replace, uint32_t* error)
{
    if (error) { *error = 0; }
    const size_t sourceSize = source ? std::strlen(source) : 0;
    const size_t destinationSize = destination ? std::strlen(destination) : 0;
    if (source && destination && sourceSize <= 4096 && destinationSize <= 4096 &&
        (!hasFileNameUtf8(source, sourceSize) || !hasFileNameUtf8(destination, destinationSize)))
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_NAME);
#else
        return systemFileFailure(error, EINVAL);
#endif
    }
    if (!source || !destination || sourceSize > 4096 || destinationSize > 4096 || std::strcmp(source, destination) == 0)
    {
#ifdef _WIN32
        return systemFileFailure(error, ERROR_INVALID_PARAMETER);
#else
        return systemFileFailure(error, EINVAL);
#endif
    }
#ifdef _WIN32
    const std::wstring from = utf8PathToWide(source);
    const std::wstring to = utf8PathToWide(destination);
    if (from.empty() || to.empty())
    {
        return systemFileFailure(error, ERROR_NO_UNICODE_TRANSLATION);
    }
    const DWORD attributes = GetFileAttributesW(from.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) { return systemFileFailure(error, GetLastError()); }
    if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
    {
        return systemFileFailure(error, ERROR_ACCESS_DENIED);
    }
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)) != FALSE ||
        systemFileFailure(error, GetLastError());
#else
    struct stat information = {};
    if (lstat(source, &information) != 0) { return systemFileFailure(error, errno); }
    if (!S_ISREG(information.st_mode))
    {
        return systemFileFailure(error, EINVAL);
    }
    if (replace)
    {
        if (::rename(source, destination) != 0)
        {
            return systemFileFailure(error, errno);
        }
    }
    else
    {
        if (::link(source, destination) != 0)
        {
            return systemFileFailure(error, errno);
        }
        // 目标已经原子发布，残留临时链接交宿主恢复时清理，不伪装成没有发布。
        ::unlink(source);
    }
    return syncParentDirectory(destination) || systemFileFailure(error, errno);
#endif
}

#if defined(_WIN32)
bool CSystem::bindInheritedOutput()
{
    const DWORD identifiers[] = { STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
    FILE* streams[] = { stdout, stderr };
    for (uint32_t index = 0; index < 2; ++index)
    {
        HANDLE source = GetStdHandle(identifiers[index]);
        if (source == nullptr || source == INVALID_HANDLE_VALUE)
        {
            continue;
        }
        const DWORD type = GetFileType(source);
        if (type != FILE_TYPE_DISK && type != FILE_TYPE_PIPE)
        {
            continue;
        }
        HANDLE copy = nullptr;
        if (!DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), &copy, 0, FALSE, DUPLICATE_SAME_ACCESS))
        {
            return false;
        }
        const int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(copy), _O_WRONLY | _O_BINARY);
        if (descriptor < 0)
        {
            CloseHandle(copy);
            return false;
        }
        const bool bound = _wfreopen(L"NUL", L"wb", streams[index]) != nullptr && _dup2(descriptor, _fileno(streams[index])) == 0;
        _close(descriptor);
        if (!bound)
        {
            return false;
        }
    }
    return true;
}

uint32_t CSystem::startDetachedProcess(const std::string& executable, const std::vector<std::string>& arguments,
    uint32_t& pid, uint64_t& monitor)
{
    return startOwnedProcess(executable, arguments, std::string(), pid, monitor);
}

uint32_t CSystem::startCapturedProcess(const std::string& executable, const std::vector<std::string>& arguments,
    const std::string& output, uint32_t& pid, uint64_t& monitor)
{
    if (output.empty())
    {
        pid = 0;
        monitor = 0;
        return 87;
    }
    return startOwnedProcess(executable, arguments, output, pid, monitor);
}

uintptr_t CSystem::processMonitorValue(uint64_t monitor)
{
    const uintptr_t value = static_cast<uintptr_t>(monitor);
    return static_cast<uint64_t>(value) == monitor && value != UINTPTR_MAX ? value : 0;
}

bool CSystem::queryProcessResources(uint64_t monitor, uint64_t& privateBytes, uint64_t& workingSet,
    uint64_t& cpuTime100ns, uint32_t& handles, uint32_t& threads)
{
    privateBytes = workingSet = cpuTime100ns = 0;
    handles = threads = 0;
    HANDLE process = monitor == 0 ? GetCurrentProcess() : reinterpret_cast<HANDLE>(processMonitorValue(monitor));
    if (process == nullptr || &privateBytes == &workingSet || &privateBytes == &cpuTime100ns ||
        &workingSet == &cpuTime100ns || &handles == &threads)
    {
        return false;
    }
    PROCESS_MEMORY_COUNTERS_EX memory = {};
    memory.cb = sizeof(memory);
    FILETIME created = {}, exited = {}, kernel = {}, user = {};
    DWORD count = 0;
    const DWORD pid = GetProcessId(process);
    if (pid == 0 || !GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)) ||
        !GetProcessTimes(process, &created, &exited, &kernel, &user) || !GetProcessHandleCount(process, &count))
    {
        return false;
    }
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Process32FirstW(snapshot, &entry))
    {
        do
        {
            if (entry.th32ProcessID == pid)
            {
                threads = entry.cntThreads;
                found = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    if (!found)
    {
        return false;
    }
    privateBytes = memory.PrivateUsage;
    workingSet = memory.WorkingSetSize;
    cpuTime100ns = (static_cast<uint64_t>(kernel.dwHighDateTime) << 32 | kernel.dwLowDateTime) +
        (static_cast<uint64_t>(user.dwHighDateTime) << 32 | user.dwLowDateTime);
    handles = count;
    return true;
}

uint64_t CSystem::openProcessMonitor(uint32_t pid)
{
    return pid == 0 ? 0 : reinterpret_cast<uintptr_t>(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
}

int32_t CSystem::pollProcessMonitor(uint64_t monitor, int32_t& exitCode)
{
    exitCode = 0;
    HANDLE process = reinterpret_cast<HANDLE>(processMonitorValue(monitor));
    if (process == nullptr)
    {
        return -1;
    }
    const DWORD state = WaitForSingleObject(process, 0);
    if (state == WAIT_TIMEOUT)
    {
        return 0;
    }
    DWORD code = 0;
    if (state != WAIT_OBJECT_0 || !GetExitCodeProcess(process, &code))
    {
        return -1;
    }
    exitCode = static_cast<int32_t>(code);
    return 1;
}

void CSystem::closeProcessMonitor(uint64_t& monitor)
{
    HANDLE process = reinterpret_cast<HANDLE>(processMonitorValue(monitor));
    if (process != nullptr)
    {
        CloseHandle(process);
    }
    monitor = 0;
}

uint32_t CSystem::setUserLoginStartup(const std::string& name, const std::string& command)
{
    if (name.empty() || name.size() > 80 ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != std::string::npos ||
        command.size() > 4096 || command.find('\0') != std::string::npos)
    {
        return 87;
    }
    const std::wstring value = utf8PathToWide(name);
    const std::wstring wide = utf8PathToWide(command);
    if ((!command.empty() && wide.empty()) || wide.size() > 260)
    {
        return ERROR_INVALID_PARAMETER;
    }
    HKEY key = nullptr;
    const wchar_t* path = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    LONG result = command.empty() ? RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_SET_VALUE, &key) :
        RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (command.empty() && result == ERROR_FILE_NOT_FOUND)
    {
        return ERROR_SUCCESS;
    }
    if (result != ERROR_SUCCESS)
    {
        return static_cast<uint32_t>(result);
    }
    result = command.empty() ? RegDeleteValueW(key, value.c_str()) :
        RegSetValueExW(key, value.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(wide.c_str()),
            static_cast<DWORD>((wide.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return command.empty() && result == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : static_cast<uint32_t>(result);
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

#if CSYSTEM_HAS_DESKTOP_API
int32_t CSystem::acquireProcessLease(const std::string& name, bool replace, uint32_t timeoutMs,
    std::vector<uint64_t>& state)
{
    return acquireNamedProcessLease(name, name, replace, timeoutMs, state);
}

int32_t CSystem::acquireProcessLease(const std::string& name, bool replace, uint32_t timeoutMs,
    std::vector<uint64_t>& state, const std::string& isolated)
{
    if (isolated.empty()) { return acquireProcessLease(name, replace, timeoutMs, state); }
    if (name.size() > 80 || isolated.size() > 40 ||
        isolated.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != std::string::npos)
    {
        return -1;
    }
    try { return acquireNamedProcessLease(name, name + ".test." + isolated, replace, timeoutMs, state); }
    catch (...) { return -1; }
}

#ifndef _WIN32
using ProcessLeaseClock = std::chrono::steady_clock;
#endif
uint32_t CSystem::startChildProcess(const std::string& executable, const std::vector<std::string>& arguments,
    uint32_t& pid, uint64_t& monitor)
{
    return startChildProcess(executable, arguments, pid, monitor, false);
}

#ifdef _WIN32
int32_t CSystem::windowsProcessJobState()
{
    BOOL assigned = FALSE;
    if (!IsProcessInJob(GetCurrentProcess(), nullptr, &assigned))
    {
        return -1;
    }
    return assigned ? 1 : 0;
}
#endif

#if defined(__linux__) && CSYSTEM_HAS_DESKTOP_API
/** 在一次性启动线程内隔离描述符表并标记为exec关闭。返回0或系统错误码。 */
int CSystem::isolateSpawnDescriptors()
{
    sigset_t blocked;
    if (sigfillset(&blocked) != 0) { return errno; }
    const int masked = pthread_sigmask(SIG_BLOCK, &blocked, nullptr);
    if (masked != 0) { return masked; }
    if (unshare(CLONE_FILES) != 0) { return errno; }
    DIR* directory = opendir("/proc/thread-self/fd");
    if (!directory) { return errno; }
    const int own = dirfd(directory);
    int error = own < 0 ? errno : 0;
    while (error == 0)
    {
        errno = 0;
        const dirent* entry = readdir(directory);
        if (!entry) { error = errno; break; }
        if (entry->d_name[0] == '.') { continue; }
        char* end = nullptr;
        const long number = std::strtol(entry->d_name, &end, 10);
        if (errno != 0 || *end != 0 || number < 0 || number > INT_MAX) { error = EIO; break; }
        if (number >= 3 && number != own && fcntl(static_cast<int>(number), F_SETFD, FD_CLOEXEC) < 0)
        {
            error = errno;
        }
    }
    if (closedir(directory) != 0 && error == 0) { error = errno; }
    return error;
}
#endif

uint32_t CSystem::startChildProcess(const std::string& executable, const std::vector<std::string>& arguments,
    uint32_t& pid, uint64_t& monitor, bool breakaway)
try
{
    pid = 0;
    monitor = 0;
#ifdef _WIN32
    return startOwnedProcess(executable, arguments, std::string(), pid, monitor, breakaway);
#else
    if (breakaway)
    {
        return ENOTSUP;
    }
    if (executable.empty() || executable[0] != '/' || executable.find('\0') != std::string::npos ||
        arguments.size() > 64)
    {
        return EINVAL;
    }
    struct sigaction childAction = {};
    if (sigaction(SIGCHLD, nullptr, &childAction) != 0)
    {
        return errno;
    }
    if (childAction.sa_handler == SIG_IGN || (childAction.sa_flags & SA_NOCLDWAIT) != 0)
    {
        return EINVAL;
    }
    std::vector<char*> command;
    command.reserve(arguments.size() + 2);
    command.push_back(const_cast<char*>(executable.c_str()));
    for (const std::string& argument : arguments)
    {
        if (argument.size() > 32760 || argument.find('\0') != std::string::npos)
        {
            return EINVAL;
        }
        command.push_back(const_cast<char*>(argument.c_str()));
    }
    command.push_back(nullptr);
    std::unique_ptr<OwnedChildMonitor> child(new OwnedChildMonitor(0, kChildRunning));
    posix_spawn_file_actions_t files;
    int error = posix_spawn_file_actions_init(&files);
    if (error != 0)
    {
        return static_cast<uint32_t>(error);
    }
    posix_spawnattr_t attributes;
    error = posix_spawnattr_init(&attributes);
    if (error != 0)
    {
        posix_spawn_file_actions_destroy(&files);
        return static_cast<uint32_t>(error);
    }
    for (int descriptor = 0; descriptor < 3 && error == 0; ++descriptor)
    {
        error = posix_spawn_file_actions_addopen(&files, descriptor, "/dev/null",
            descriptor == 0 ? O_RDONLY : O_WRONLY, 0);
    }
    short flags = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
#ifdef __APPLE__
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
    flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
#else
    error = ENOTSUP;
#endif
#else
    // 动态探测避免提高链接ABI版本；缺失时不能以继承所有fd作为退路。
    typedef int (*AddCloseFrom)(posix_spawn_file_actions_t* actions, int first);
    const AddCloseFrom closeFrom = reinterpret_cast<AddCloseFrom>(dlsym(RTLD_DEFAULT,
        "posix_spawn_file_actions_addclosefrom_np"));
    if (error == 0)
    {
#ifdef __linux__
        if (closeFrom) { error = closeFrom(&files, 3); }
#else
        error = closeFrom ? closeFrom(&files, 3) : ENOTSUP;
#endif
    }
#endif
    sigset_t mask, defaults;
    if (sigemptyset(&mask) != 0 || sigemptyset(&defaults) != 0 ||
        sigaddset(&defaults, SIGINT) != 0 || sigaddset(&defaults, SIGTERM) != 0 ||
        sigaddset(&defaults, SIGPIPE) != 0 || sigaddset(&defaults, SIGCHLD) != 0)
    {
        if (error == 0)
        {
            error = errno;
        }
    }
    if (error == 0)
    {
        error = posix_spawnattr_setsigmask(&attributes, &mask);
    }
    if (error == 0)
    {
        error = posix_spawnattr_setsigdefault(&attributes, &defaults);
    }
    if (error == 0)
    {
        error = posix_spawnattr_setflags(&attributes, flags);
    }
    pid_t created = 0;
    if (error == 0)
    {
#ifdef __APPLE__
        char** environment = *_NSGetEnviron();
#else
        char** environment = environ;
#endif
#ifdef __linux__
        if (!closeFrom)
        {
            // 旧glibc的慢路径仅在启动时运行。调用线程持有所有参数直到辅助线程交回真实PID。
            try
            {
                std::thread worker([&]() {
                    error = isolateSpawnDescriptors();
                    if (error == 0)
                    {
                        error = posix_spawn(&created, executable.c_str(), &files, &attributes, command.data(), environment);
                    }
                });
                worker.join();
            }
            catch (const std::system_error& failure) { error = failure.code().value(); }
            catch (const std::bad_alloc&) { error = ENOMEM; }
        }
        else
#endif
        {
            error = posix_spawn(&created, executable.c_str(), &files, &attributes, command.data(), environment);
        }
    }
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&files);
    if (error != 0)
    {
        return static_cast<uint32_t>(error);
    }
    child->first = created;
    pid = static_cast<uint32_t>(created);
    monitor = reinterpret_cast<uintptr_t>(child.release());
    return 0;
#endif
}
catch (const std::bad_alloc&)
{
    pid = 0;
    monitor = 0;
#ifdef _WIN32
    return ERROR_NOT_ENOUGH_MEMORY;
#else
    return ENOMEM;
#endif
}
catch (...)
{
    pid = 0;
    monitor = 0;
#ifdef _WIN32
    return ERROR_INVALID_PARAMETER;
#else
    return EINVAL;
#endif
}

#ifndef _WIN32
int32_t CSystem::pollProcessMonitor(uint64_t monitor, int32_t& exitCode)
{
    exitCode = 0;
    const uintptr_t value = static_cast<uintptr_t>(monitor);
    if (value == 0 || static_cast<uint64_t>(value) != monitor)
    {
        return -1;
    }
    OwnedChildMonitor* child = reinterpret_cast<OwnedChildMonitor*>(value);
    int32_t& result = child->second;
    if (result == kChildUnwaitable)
    {
        return -1;
    }
    if (result == kChildRunning)
    {
        int status = 0;
        pid_t waited;
        do
        {
            waited = waitpid(child->first, &status, WNOHANG);
        } while (waited < 0 && errno == EINTR);
        if (waited == 0)
        {
            return 0;
        }
        if (waited != child->first || (!WIFEXITED(status) && !WIFSIGNALED(status)))
        {
            if (waited < 0 && errno == ECHILD)
            {
                result = kChildUnwaitable;
            }
            return -1;
        }
        result = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }
    exitCode = result;
    return 1;
}

void CSystem::closeProcessMonitor(uint64_t& monitor)
{
    if (monitor == 0)
    {
        return;
    }
    int32_t code = 0;
    const uintptr_t value = static_cast<uintptr_t>(monitor);
    if (value == 0 || static_cast<uint64_t>(value) != monitor)
    {
        return;
    }
    OwnedChildMonitor* child = reinterpret_cast<OwnedChildMonitor*>(value);
    if (pollProcessMonitor(monitor, code) != 1 && child->second != kChildUnwaitable)
    {
        return;
    }
    delete child;
    monitor = 0;
}
#endif

std::string CSystem::sharedApplicationDataDirectory()
try
{
#ifdef _WIN32
    wchar_t directory[MAX_PATH] = {};
    if (SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, SHGFP_TYPE_CURRENT, directory) != S_OK)
    {
        return "";
    }
    return widePathToUtf8(directory);
#elif defined(__APPLE__)
    return "/Users/Shared";
#elif defined(__linux__)
    return "/var/tmp";
#else
    return "";
#endif
}
catch (...)
{
    return "";
}

bool CSystem::systemBootIdentity(std::string& identity)
try
{
    identity.clear();
    uint8_t uuidBytes[16] = {};
#ifdef _WIN32
    // Native信息类不作静态链接依赖；未知系统上失败，不另选不一致的启动身份。
    typedef LONG (WINAPI* QuerySystemInformation)(ULONG informationClass, PVOID buffer, ULONG bytes, PULONG returned);
    HMODULE module = GetModuleHandleW(L"ntdll.dll");
    QuerySystemInformation query = module ? reinterpret_cast<QuerySystemInformation>(
        GetProcAddress(module, "NtQuerySystemInformation")) : nullptr;
    uint64_t alignedInformation[8] = {};
    uint8_t* information = reinterpret_cast<uint8_t*>(alignedInformation);
    ULONG returned = 0;
    if (!query || query(90, information, sizeof(alignedInformation), &returned) != 0 ||
        returned < 20 || returned > sizeof(alignedInformation))
    {
        return false;
    }
    // GUID前三个整数字段以小端布局保存，后8字节按字段顺序；不截断或散列。
    const uint32_t order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    for (size_t index = 0; index < 16; ++index)
    {
        uuidBytes[index] = information[order[index]];
    }
#else
    char text[64] = {};
    size_t length = 0;
#if defined(__APPLE__)
    size_t received = sizeof(text);
    if (::sysctlbyname("kern.bootsessionuuid", text, &received, nullptr, 0) != 0 ||
        received != 37 || text[36] != '\0')
    {
        return false;
    }
    length = 36;
#elif defined(__linux__)
    const int file = ::open("/proc/sys/kernel/random/boot_id", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (file < 0)
    {
        return false;
    }
    ssize_t received = 0;
    do
    {
        received = ::read(file, text, sizeof(text));
    } while (received < 0 && errno == EINTR);
    const int closed = ::close(file);
    if (closed != 0 || received < 0)
    {
        return false;
    }
    length = static_cast<size_t>(received);
    if (length == 37 && text[36] == '\n')
    {
        --length;
    }
#else
    return false;
#endif
    if (length != 36)
    {
        return false;
    }
    size_t digit = 0;
    for (size_t index = 0; index < length; ++index)
    {
        if (index == 8 || index == 13 || index == 18 || index == 23)
        {
            if (text[index] != '-')
            {
                return false;
            }
            continue;
        }
        const char byte = text[index];
        uint8_t value = 0;
        if (byte >= '0' && byte <= '9')
        {
            value = static_cast<uint8_t>(byte - '0');
        }
        else if (byte >= 'a' && byte <= 'f')
        {
            value = static_cast<uint8_t>(byte - 'a' + 10);
        }
        else if (byte >= 'A' && byte <= 'F')
        {
            value = static_cast<uint8_t>(byte - 'A' + 10);
        }
        else
        {
            return false;
        }
        uuidBytes[digit / 2] = static_cast<uint8_t>((uuidBytes[digit / 2] << 4) | value);
        ++digit;
    }
#endif
    bool nonzero = false;
    const char hex[] = "0123456789abcdef";
    std::string result(32, '0');
    for (size_t index = 0; index < 16; ++index)
    {
        nonzero = nonzero || uuidBytes[index] != 0;
        result[index * 2] = hex[uuidBytes[index] >> 4];
        result[index * 2 + 1] = hex[uuidBytes[index] & 15];
    }
    if (!nonzero)
    {
        return false;
    }
    identity.swap(result);
    return true;
}
catch (...)
{
    identity.clear();
    return false;
}

bool CSystem::initializeSharedAtomicFile(const std::string& path, uint32_t words)
{
    const std::string token = uuid(0);
    if (token.empty())
    {
        return false;
    }
    const std::string temporary = path + ".prepare-" + token;
    const std::wstring wideTemporary = utf8PathToWide(temporary);
    const std::wstring destination = utf8PathToWide(path);
    if (wideTemporary.empty() || destination.empty())
    {
        return false;
    }
    intptr_t file = openFileHandle(temporary.c_str(), 2);
    if (file == -1)
    {
        return false;
    }
    /** 只清理本调用已排他取得的临时文件；原子安装成功后旧临时路径可不存在
    @param [in] value 作用域占位指针，不解引用
    */
    const auto cleanup = [&file, &wideTemporary](void* value)
    {
        (void)value;
        closeFileHandle(&file);
        uint32_t ignored = 0;
        deleteFile(wideTemporary, &ignored);
    };
    std::unique_ptr<void, decltype(cleanup)> temporaryOwner(&file, cleanup);
    const uint8_t zeros[65536] = {};
    const uint64_t bytes = static_cast<uint64_t>(words) * 8;
    uint64_t offset = 0;
    while (offset < bytes)
    {
        const uint32_t count = static_cast<uint32_t>((std::min<uint64_t>)(sizeof(zeros), bytes - offset));
        if (!writeFileHandle(file, offset, zeros, count))
        {
            return false;
        }
        offset += count;
    }
    if (!closeFileHandle(&file))
    {
        return false;
    }
    // 绝不把部分文件放到固定入口；并发创建者只会映射一个已经完成的后备对象。
    return installFileIfAbsent(wideTemporary, destination) || plainFileUtf8(path);
}

int32_t CSystem::compareDirectoryIdentityUtf8(const std::string& left, const std::string& right)
try
{
    if (left.empty() || right.empty() || left.find('\0') != std::string::npos || right.find('\0') != std::string::npos)
    {
        return -1;
    }
#ifdef _WIN32
    // 保持两个句柄存活，避免比较期间的目录替换或文件号重用。
    const auto openDirectory = [](const std::wstring& name) -> HANDLE {
        return CreateFileW(name.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    };
    const HANDLE first = openDirectory(utf8PathToWide(left));
    if (first == INVALID_HANDLE_VALUE) { return -1; }
    std::unique_ptr<void, decltype(&::CloseHandle)> firstOwner(first, &::CloseHandle);
    const HANDLE second = openDirectory(utf8PathToWide(right));
    if (second == INVALID_HANDLE_VALUE) { return -1; }
    std::unique_ptr<void, decltype(&::CloseHandle)> secondOwner(second, &::CloseHandle);
    BY_HANDLE_FILE_INFORMATION a = {}, b = {};
    if (!GetFileInformationByHandle(first, &a) || !GetFileInformationByHandle(second, &b) ||
        !(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !(b.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { return -1; }
    // FileIdInfo 的缓冲区由 64 位卷号和 128 位文件号组成；旧 SDK 也可按相同布局查询。
    uint64_t firstId[3] = {}, secondId[3] = {};
    const FILE_INFO_BY_HANDLE_CLASS idClass = static_cast<FILE_INFO_BY_HANDLE_CLASS>(18);
    const bool hasFirst = GetFileInformationByHandleEx(first, idClass, firstId, sizeof(firstId)) != FALSE;
    const bool hasSecond = GetFileInformationByHandleEx(second, idClass, secondId, sizeof(secondId)) != FALSE;
    if (hasFirst && hasSecond)
    {
        if ((firstId[1] == 0 && firstId[2] == 0) || (secondId[1] == 0 && secondId[2] == 0))
        {
            return -1;
        }
        return std::memcmp(firstId, secondId, sizeof(firstId)) == 0 ? 1 : 0;
    }
    if ((a.nFileIndexHigh == 0 && a.nFileIndexLow == 0) || (b.nFileIndexHigh == 0 && b.nFileIndexLow == 0)) { return -1; }
    return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber && a.nFileIndexHigh == b.nFileIndexHigh &&
        a.nFileIndexLow == b.nFileIndexLow ? 1 : 0;
#else
    struct stat a = {}, b = {};
    if (stat(left.c_str(), &a) != 0 || stat(right.c_str(), &b) != 0 || !S_ISDIR(a.st_mode) || !S_ISDIR(b.st_mode)) { return -1; }
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino ? 1 : 0;
#endif
}
catch (...)
{
    return -1;
}

int32_t CSystem::pathEntryStateUtf8(const std::string& path)
{
    if (path.empty() || path.find('\0') != std::string::npos)
    {
        return -1;
    }
    try
    {
#ifdef _WIN32
        const std::wstring native = utf8PathToWide(path);
        if (native.empty())
        {
            return -1;
        }
        if (GetFileAttributesW(native.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            return 1;
        }
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
#else
        struct stat information = {};
        if (lstat(path.c_str(), &information) == 0)
        {
            return 1;
        }
        return errno == ENOENT ? 0 : -1;
#endif
    }
    catch (...)
    {
        return -1;
    }
}

bool CSystem::openSharedAtomicFile(const std::string& path, uint32_t words, std::vector<uint64_t>& state, bool create)
{
    if (!state.empty() || path.empty() || path.find('\0') != std::string::npos ||
        words == 0 || words > UINT32_MAX / 8)
    {
        return false;
    }
#if !defined(_MSC_VER) && (!defined(__GCC_ATOMIC_LLONG_LOCK_FREE) || __GCC_ATOMIC_LLONG_LOCK_FREE != 2)
    // 不支持原生整宽原子的目标明确拒绝，禁止由libatomic隐藏锁实现代替。
    return false;
#else
    const uint64_t bytes = static_cast<uint64_t>(words) * 8;
    std::vector<uint64_t> opened;
    try
    {
        // 先完成可能抛异常的分配，随后每项系统资源立即登记，回收不分配。
        opened.assign(4, 0);
#ifdef _WIN32
        const std::wstring nativePath = utf8PathToWide(path);
        if (nativePath.empty())
        {
            return false;
        }
        HANDLE file = INVALID_HANDLE_VALUE;
        const uint64_t begin = monotonicMilliseconds();
        bool installed = false;
        for (;;)
        {
            file = CreateFileW(nativePath.c_str(), GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (file != INVALID_HANDLE_VALUE) { break; }
            const DWORD error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND && create && !installed)
            {
                installed = true;
                if (!initializeSharedAtomicFile(path, words)) { return false; }
                continue;
            }
            // 原子改名的目标先可见，发布者的DELETE句柄随后才关闭；不放宽后备对象的删除共享。
            // 只重试这一短暂共享冲突，启动冷路径最多等待一秒，持续占用和其他错误均正常返回失败。
            const uint64_t now = monotonicMilliseconds();
            if (error != ERROR_SHARING_VIOLATION || now < begin || now - begin >= 1000)
            {
                return false;
            }
            Sleep(1);
        }
        opened[0] = reinterpret_cast<uint64_t>(file);
        BY_HANDLE_FILE_INFORMATION information = {};
        LARGE_INTEGER size = {};
        if (!GetFileInformationByHandle(file, &information) || information.nNumberOfLinks == 0 ||
            (information.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
            !GetFileSizeEx(file, &size) || static_cast<uint64_t>(size.QuadPart) != bytes)
        {
            closeSharedAtomicFile(opened);
            return false;
        }
        // 文件已经完整初始化；映射不扩展文件，不依赖文件系统对扩展区的零值保证。
        HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READWRITE, 0, static_cast<DWORD>(bytes), nullptr);
        if (mapping == nullptr)
        {
            closeSharedAtomicFile(opened);
            return false;
        }
        opened[1] = reinterpret_cast<uint64_t>(mapping);
        void* address = MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, static_cast<SIZE_T>(bytes));
        if (address == nullptr)
        {
            closeSharedAtomicFile(opened);
            return false;
        }
        opened[2] = reinterpret_cast<uint64_t>(address);
#else
        int file = ::open(path.c_str(), O_RDWR | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        if (file < 0 && errno == ENOENT && create && initializeSharedAtomicFile(path, words))
        {
            file = ::open(path.c_str(), O_RDWR | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        }
        if (file < 0)
        {
            return false;
        }
        // 编码为fd+1，零始终表示未拥有；fd=0也可正确回收。
        opened[0] = static_cast<uint64_t>(file) + 1;
        struct stat information = {};
        // POSIX排他安装使用link后删临时别名；允许这个窗口的多链接，不更换或截断inode。
        if (fstat(file, &information) != 0 || !S_ISREG(information.st_mode) || information.st_nlink == 0 ||
            static_cast<uint64_t>(information.st_size) != bytes)
        {
            closeSharedAtomicFile(opened);
            return false;
        }
        void* address = mmap(nullptr, static_cast<size_t>(bytes), PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
        if (address == MAP_FAILED)
        {
            closeSharedAtomicFile(opened);
            return false;
        }
        opened[2] = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(address));
#endif
        opened[3] = words;
        if ((opened[2] & 7) != 0)
        {
            closeSharedAtomicFile(opened);
            return false;
        }
        state.swap(opened);
        return true;
    }
    catch (...)
    {
        closeSharedAtomicFile(opened);
        return false;
    }
#endif
}

bool CSystem::readSharedAtomicFile(const std::vector<uint64_t>& state, uint32_t index, uint64_t& value)
{
    if (state.size() != 4 || state[2] == 0 || (state[2] & 7) != 0 || index >= state[3])
    {
        return false;
    }
#if defined(_MSC_VER)
    volatile __int64* word = reinterpret_cast<volatile __int64*>(static_cast<uintptr_t>(state[2])) + index;
    value = static_cast<uint64_t>(_InterlockedCompareExchange64(word, 0, 0));
    return true;
#elif defined(__GCC_ATOMIC_LLONG_LOCK_FREE) && __GCC_ATOMIC_LLONG_LOCK_FREE == 2
    const uint64_t* word = reinterpret_cast<const uint64_t*>(static_cast<uintptr_t>(state[2])) + index;
    value = __atomic_load_n(word, __ATOMIC_ACQUIRE);
    return true;
#else
    return false;
#endif
}

int32_t CSystem::compareExchangeSharedAtomicFile(const std::vector<uint64_t>& state,
    uint32_t index, uint64_t& expected, uint64_t desired)
{
    if (state.size() != 4 || state[2] == 0 || (state[2] & 7) != 0 || index >= state[3])
    {
        return -1;
    }
#if defined(_MSC_VER)
    volatile __int64* word = reinterpret_cast<volatile __int64*>(static_cast<uintptr_t>(state[2])) + index;
    const uint64_t actual = static_cast<uint64_t>(_InterlockedCompareExchange64(word,
        static_cast<__int64>(desired), static_cast<__int64>(expected)));
    if (actual == expected)
    {
        return 1;
    }
    expected = actual;
    return 0;
#elif defined(__GCC_ATOMIC_LLONG_LOCK_FREE) && __GCC_ATOMIC_LLONG_LOCK_FREE == 2
    uint64_t* word = reinterpret_cast<uint64_t*>(static_cast<uintptr_t>(state[2])) + index;
    return __atomic_compare_exchange_n(word, &expected, desired, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) ? 1 : 0;
#else
    (void)expected;
    (void)desired;
    return -1;
#endif
}

#ifdef _WIN32
bool CSystem::flushSharedAtomicFile(const std::vector<uint64_t>& state)
{
    if (state.size() != 4 || !state[0] || !state[1] || !state[2] || !state[3]) { return false; }
    const void* view = reinterpret_cast<const void*>(static_cast<uintptr_t>(state[2]));
    return FlushViewOfFile(view, 0) != FALSE &&
        FlushFileBuffers(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(state[0]))) != FALSE;
}
#endif

bool CSystem::closeSharedAtomicFile(std::vector<uint64_t>& state)
{
    if (state.empty())
    {
        return true;
    }
    if (state.size() != 4)
    {
        return false;
    }
#ifdef _WIN32
    if (state[2] != 0)
    {
        if (!UnmapViewOfFile(reinterpret_cast<void*>(static_cast<uintptr_t>(state[2]))))
        {
            return false;
        }
        state[2] = 0;
    }
    if (state[1] != 0)
    {
        if (!CloseHandle(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(state[1]))))
        {
            return false;
        }
        state[1] = 0;
    }
    if (state[0] != 0)
    {
        if (!CloseHandle(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(state[0]))))
        {
            return false;
        }
        state[0] = 0;
    }
#else
    if (state[2] != 0)
    {
        if (state[3] == 0 || state[3] > UINT32_MAX / 8 ||
            munmap(reinterpret_cast<void*>(static_cast<uintptr_t>(state[2])), static_cast<size_t>(state[3] * 8)) != 0)
        {
            return false;
        }
        state[2] = 0;
    }
    if (state[0] != 0)
    {
        if (state[0] - 1 > INT32_MAX)
        {
            return false;
        }
        const int file = static_cast<int>(state[0] - 1);
        // POSIX close发生EINTR后描述符可能已经释放，不能重试误关另一个线程新开的文件。
        state[0] = 0;
        if (::close(file) != 0)
        {
            state.clear();
            return false;
        }
    }
#endif
    state.clear();
    return true;
}

/** 取得桌面角色的独占租约；替换竞争者仅在单调期限内重试。
@param [in] name,slot 就绪角色名及实际互斥对象或锁文件使用的名称
@param [in] replace,timeoutMs 遇到占用时是否通知旧主停止及替换等待上限（毫秒）
@param [in,out] state 输入为空，成功后持有三个租约字段，由取得租约的线程释放
@return 1 表示取得，0 表示普通复用，-1 表示错误或超时
*/
int32_t CSystem::acquireNamedProcessLease(const std::string& name, const std::string& slot, bool replace,
    uint32_t timeoutMs, std::vector<uint64_t>& state)
{
    if (!state.empty() || name.empty() || name.size() > 80 || timeoutMs > 30000 ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != std::string::npos)
    {
        return -1;
    }
    try
    {
        // 准备输出存储及全部对象名称后再取得系统资源；不能因异常遗留已拥有的租约。
        state.reserve(3);
#ifdef _WIN32
        LARGE_INTEGER start = {}, frequency = {};
        if (replace && timeoutMs != 0)
        {
            ::QueryPerformanceFrequency(&frequency);
            ::QueryPerformanceCounter(&start);
        }
        const auto elapsed = [&]() { return windowsWaitElapsed(start, frequency); };
#elif defined(__linux__) || defined(__APPLE__)
        std::chrono::steady_clock::time_point start;
        if (replace && timeoutMs != 0)
        {
            start = ProcessLeaseClock::now();
        }
        const auto elapsed = [&]()
        {
            return std::chrono::duration<double, std::milli>(ProcessLeaseClock::now() - start).count();
        };
#endif
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
        bool retry = false;
        const auto waitForRetry = [&]() -> bool
        {
            if (timeoutMs == 0)
            {
                return false;
            }
            const double used = elapsed();
            if (used >= timeoutMs)
            {
                return false;
            }
            // 系统按整毫秒休眠，剩余不足一毫秒时睡一毫秒；醒来先检查期限再争锁。
            CSystem::Sleep((std::min<uint32_t>)(20, timeoutMs - static_cast<uint32_t>(used)));
            retry = true;
            return elapsed() < timeoutMs;
        };
#endif
#ifdef _WIN32
        // 固定Global名称保证不同安装目录使用同一个角色租约
        const std::string prefix = "Global\\xyls." + slot;
        const std::string ownerName = prefix + ".owner";
        const std::string stopName = prefix + ".stop";
        const std::string readyName = "Global\\xyls." + name + ".ready." + std::to_string(currentProcessPid());
        // 新建时即取得所有权。Windows 允许同线程递归等待已有互斥量，不能用等待成功判断租约空闲。
        HANDLE owner = nullptr;
        for (;;)
        {
            ::SetLastError(ERROR_SUCCESS);
            owner = ::CreateMutexA(nullptr, TRUE, ownerName.c_str());
            if (owner == nullptr)
            {
                return -1;
            }
            if (::GetLastError() != ERROR_ALREADY_EXISTS)
            {
                break;
            }
            HANDLE stop = ::OpenEventA(replace ? EVENT_MODIFY_STATE : SYNCHRONIZE, FALSE, stopName.c_str());
            if (stop == nullptr && ::GetLastError() == ERROR_FILE_NOT_FOUND)
            {
                // 外部可能仍持有已释放互斥量的引用。无活动停止事件时，允许取得空闲或遗弃的锁。
                const DWORD acquired = ::WaitForSingleObject(owner, 0);
                if (acquired == WAIT_OBJECT_0 || acquired == WAIT_ABANDONED)
                {
                    break;
                }
                if (acquired != WAIT_TIMEOUT)
                {
                    ::CloseHandle(owner);
                    return -1;
                }
            }
            if (stop != nullptr)
            {
                if (replace)
                {
                    ::SetEvent(stop);
                }
                ::CloseHandle(stop);
            }
            ::CloseHandle(owner);
            if (!replace)
            {
                return 0;
            }
            if (!waitForRetry())
            {
                return -1;
            }
        }
        // 线程也可能在重试争锁期间被挂起；提交新持有者之前再次判定该次取得是否及时。
        if (retry && elapsed() >= timeoutMs)
        {
            ::ReleaseMutex(owner);
            ::CloseHandle(owner);
            return -1;
        }
        ::SetLastError(ERROR_SUCCESS);
        HANDLE stop = CreateEventA(nullptr, TRUE, FALSE, stopName.c_str());
        const bool reusedStop = stop != nullptr && ::GetLastError() == ERROR_ALREADY_EXISTS;
        ::SetLastError(ERROR_SUCCESS);
        HANDLE ready = CreateEventA(nullptr, TRUE, FALSE, readyName.c_str());
        // 同一角色和 PID 只发布一份就绪记录，第二个隔离槽不能覆盖它。
        if (stop == nullptr || ready == nullptr || ::GetLastError() == ERROR_ALREADY_EXISTS)
        {
            if (stop != nullptr)
            {
                CloseHandle(stop);
            }
            if (ready != nullptr)
            {
                CloseHandle(ready);
            }
            ReleaseMutex(owner);
            CloseHandle(owner);
            return -1;
        }
        if (reusedStop)
        {
            ResetEvent(stop);
        }
        // reserve(3) 已在打开句柄前完成，以下三个整数直接写入现有容量。
        state.push_back(reinterpret_cast<uint64_t>(owner));
        state.push_back(reinterpret_cast<uint64_t>(stop));
        state.push_back(reinterpret_cast<uint64_t>(ready));
        return 1;
#elif defined(__linux__) || defined(__APPLE__)
        const std::string file = "/tmp/xyls." + slot + ".lease";
        const uint32_t record[3] = { currentProcessPid(), 0, 0 };
        const std::string readyFile = "/tmp/xyls." + name + ".ready." + std::to_string(record[0]);
        const int descriptor = open(file.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0666);
        if (descriptor < 0)
        {
            return -1;
        }
        struct stat info;
        if (fstat(descriptor, &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink != 1)
        {
            close(descriptor);
            return -1;
        }
        while (flock(descriptor, LOCK_EX | LOCK_NB) != 0)
        {
            if (errno != EWOULDBLOCK && errno != EAGAIN)
            {
                close(descriptor);
                return -1;
            }
            if (!replace)
            {
                close(descriptor);
                return 0;
            }
            const uint32_t requested = 1;
            if (pwrite(descriptor, &requested, 4, 8) != 4 || !waitForRetry())
            {
                close(descriptor); return -1;
            }
        }
        if (retry && elapsed() >= timeoutMs)
        {
            close(descriptor);
            return -1;
        }
        const int ready = open(readyFile.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0644);
        if (ready < 0 || fstat(ready, &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink != 1 ||
            flock(ready, LOCK_EX | LOCK_NB) != 0 || pwrite(descriptor, record, sizeof(record), 0) != sizeof(record))
        {
            if (ready >= 0)
            {
                close(ready);
            }
            close(descriptor); return -1;
        }
        const uint32_t zero = 0;
        if (pwrite(ready, &zero, 4, 0) != 4)
        {
            close(ready);
            close(descriptor);
            return -1;
        }
        state.push_back(descriptor);
        state.push_back(ready);
        state.push_back(0);
        return 1;
#else
        (void)replace; (void)slot;
        return -1;
#endif
    }
    catch (...)
    {
        // 输出容量和对象名称均在取得句柄前准备。
        state.clear();
        return -1;
    }
}

bool CSystem::setProcessLeaseReady(const std::vector<uint64_t>& state, bool ready)
{
    if (state.size() != 3)
    {
        return false;
    }
#ifdef _WIN32
    return (ready ? SetEvent(reinterpret_cast<HANDLE>(state[2])) : ResetEvent(reinterpret_cast<HANDLE>(state[2]))) != 0;
#elif defined(__linux__) || defined(__APPLE__)
    const uint32_t value = ready ? 1 : 0;
    return pwrite(static_cast<int>(state[1]), &value, 4, 0) == 4;
#else
    (void)ready;
    return false;
#endif
}

int32_t CSystem::processLeaseStopState(const std::vector<uint64_t>& state)
{
    if (state.size() != 3)
    {
        return -1;
    }
#ifdef _WIN32
    const DWORD result = WaitForSingleObject(reinterpret_cast<HANDLE>(state[1]), 0);
    if (result == WAIT_TIMEOUT)
    {
        return 0;
    }
    return result == WAIT_OBJECT_0 ? 1 : -1;
#elif defined(__linux__) || defined(__APPLE__)
    uint32_t value = 0;
    ssize_t received;
    do
    {
        received = pread(static_cast<int>(state[0]), &value, sizeof(value), 8);
    }
    while (received < 0 && errno == EINTR);
    if (received != static_cast<ssize_t>(sizeof(value)))
    {
        return -1;
    }
    return value != 0 ? 1 : 0;
#else
    return -1;
#endif
}

bool CSystem::processLeaseStopRequested(const std::vector<uint64_t>& state)
{
    return processLeaseStopState(state) != 0;
}

void CSystem::releaseProcessLease(std::vector<uint64_t>& state)
{
    if (state.size() != 3)
    {
        state.clear();
        return;
    }
    setProcessLeaseReady(state, false);
#ifdef _WIN32
    CloseHandle(reinterpret_cast<HANDLE>(state[2]));
    CloseHandle(reinterpret_cast<HANDLE>(state[1]));
    ReleaseMutex(reinterpret_cast<HANDLE>(state[0]));
    CloseHandle(reinterpret_cast<HANDLE>(state[0]));
#elif defined(__linux__) || defined(__APPLE__)
    close(static_cast<int>(state[1]));
    close(static_cast<int>(state[0]));
#endif
    state.clear();
}

bool CSystem::isProcessLeaseReady(const std::string& name, uint32_t pid)
{
    if (pid == 0 || pid > INT32_MAX || name.empty() || name.size() > 80 ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != std::string::npos)
    {
        return false;
    }
#ifdef _WIN32
    const std::string key = "Global\\xyls." + name + ".ready." + std::to_string(pid);
    HANDLE ready = OpenEventA(SYNCHRONIZE, FALSE, key.c_str());
    if (ready == nullptr)
    {
        return false;
    }
    const bool result = WaitForSingleObject(ready, 0) == WAIT_OBJECT_0;
    CloseHandle(ready);
    return result && !processDefinitelyExited(pid);
#elif defined(__linux__) || defined(__APPLE__)
    const std::string key = "/tmp/xyls." + name + ".ready." + std::to_string(pid);
    // 先无阻塞打开再核对文件类型，异常的就绪记录不应挂起查询。
    const int descriptor = open(key.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (descriptor < 0)
    {
        return false;
    }
    uint32_t value = 0;
    struct stat info;
    const bool result = fstat(descriptor, &info) == 0 && S_ISREG(info.st_mode) && info.st_nlink == 1 &&
        flock(descriptor, LOCK_SH | LOCK_NB) != 0 && (errno == EWOULDBLOCK || errno == EAGAIN) &&
        pread(descriptor, &value, 4, 0) == 4 && value == 1;
    close(descriptor);
    return result && (kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM);
#else
    return false;
#endif
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

bool CSystem::secureRandomBytes(uint8_t* output, uint32_t size)
{
    if ((output == nullptr && size != 0) || size > 8192)
    {
        return false;
    }
    if (size == 0)
    {
        return true;
    }
    bool success = false;
#ifdef _WIN32
    success = BCryptGenRandom(nullptr, output, size, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#elif defined(__APPLE__)
    success = SecRandomCopyBytes(kSecRandomDefault, size, output) == 0;
#elif defined(__linux__) && !defined(__EMSCRIPTEN__) && defined(SYS_getrandom)
    uint32_t offset = 0;
    uint32_t interruptions = 0;
    while (offset < size)
    {
        const uint32_t count = (std::min)(size - offset, 256U);
        const long received = syscall(SYS_getrandom, output + offset, count, GRND_NONBLOCK);
        if (received < 0 && errno == EINTR && interruptions < 8)
        {
            ++interruptions;
            continue;
        }
        if (received <= 0 || static_cast<uint64_t>(received) > count)
        {
            break;
        }
        offset += static_cast<uint32_t>(received);
    }
    success = offset == size;
#endif
    if (!success)
    {
        // 仅用于防止失败清理被优化掉，不作为任何跨线程同步手段
        volatile uint8_t* target = output;
        for (uint32_t index = 0; index < size; ++index)
        {
            target[index] = 0;
        }
    }
    return success;
}

int32_t CSystem::secureRandomBytesCallback(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return secureRandomBytes(output, size) ? 0 : -1;
}

#ifdef CSYSTEM_SHARED_IDENTITY
// 0 未配置，1 已串行配置，2 已尝试发布。查询在配置完成前不访问目录字符串。
static std::atomic<uint32_t> s_processDirectoryState(0);
#endif

bool CSystem::setProcessDirectory(const std::string& directory)
{
#ifdef CSYSTEM_SHARED_IDENTITY
    if (s_processDirectoryState.load(std::memory_order_acquire) == 2)
    {
        return directory == processDirectory();
    }
    if (directory.empty() || directory.find('\0') != std::string::npos)
    {
        return false;
    }
#ifdef _WIN32
    const std::wstring path = utf8PathToWide(directory);
    const bool driveAbsolute = path.size() >= 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/');
    const bool networkAbsolute = path.size() >= 3 && path.compare(0, 2, L"\\\\") == 0;
    if (!driveAbsolute && !networkAbsolute)
    {
        return false;
    }
    const DWORD attributes = ::GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        return false;
    }
#else
    const int descriptor = openProcessDirectory(directory);
    if (descriptor < 0)
    {
        return false;
    }
    ::close(descriptor);
#endif
    processDirectory() = directory;
    s_processDirectoryState.store(1, std::memory_order_release);
    return true;
#else
    return directory.empty();
#endif
}

// 按单字符分隔字符串，函数开始时清空输出数组。
void CSystem::split(std::vector<std::string>& result, const std::string& splitString, char separateCharacter)
{
    result.clear();
    size_t splitCount = 1;
    size_t lastPosition = 0;
    size_t index = splitString.find(separateCharacter, lastPosition);
    while (index != std::string::npos)
    {
        ++splitCount;
        lastPosition = index + 1;
        index = splitString.find(separateCharacter, lastPosition);
    }
    result.reserve(splitCount);

    lastPosition = 0;
    index = splitString.find(separateCharacter, lastPosition);
    while (index != std::string::npos)
    {
        result.emplace_back(splitString, lastPosition, index - lastPosition);
        lastPosition = index + 1;
        index = splitString.find(separateCharacter, lastPosition);
    }
    result.emplace_back(splitString, lastPosition);
}

void CSystem::setSystemError(std::string* errorText, const std::string& value)
{
    if (errorText != nullptr)
    {
        *errorText = value;
    }
}

std::string CSystem::widePathToUtf8(const std::wstring& text)
{
    try
    {
#ifdef _WIN32
        if (text.empty() || text.size() > static_cast<size_t>(INT32_MAX))
        {
            return "";
        }
        const int32_t count = static_cast<int32_t>(text.size());
        const int32_t required = ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), count, nullptr, 0, nullptr, nullptr);
        if (required <= 0)
        {
            return "";
        }
        std::string result(static_cast<size_t>(required), '\0');
        if (::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), count, &result[0], required, nullptr, nullptr) != required)
        {
            return "";
        }
        return result;
#elif defined(__unix__) || defined(__APPLE__)
        std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
        return converter.to_bytes(text);
#else
        return "";
#endif
    }
    catch (...)
    {
        return "";
    }
}

#ifdef _MSC_VER
BOOL CALLBACK CSystem::findWindowCallback(HWND window, LPARAM context)
{
    std::pair<uint32_t, HWND>* query = reinterpret_cast<std::pair<uint32_t, HWND>*>(context);
    DWORD processId = 0;
    ::GetWindowThreadProcessId(window, &processId);
    if (processId == query->first)
    {
        query->second = window;
        return FALSE;
    }
    return TRUE;
}

BOOL CALLBACK CSystem::findVisibleWindowCallback(HWND window, LPARAM context)
{
    std::pair<uint32_t, HWND>* query = reinterpret_cast<std::pair<uint32_t, HWND>*>(context);
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    if (processId == query->first && IsWindowVisible(window))
    {
        query->second = window;
        return FALSE;
    }
    return TRUE;
}
#endif

#if CSYSTEM_HAS_DESKTOP_API
int CSystem::getConsoleCharacter()
{
#ifdef _WIN32
    return ::_getch();
#elif defined(__unix__) || defined(__APPLE__)
    struct termios previous = {}, current = {};
    if (::tcgetattr(STDIN_FILENO, &previous) != 0)
    {
        return ::getchar();
    }
    current = previous;
    current.c_lflag &= ~(ICANON | ECHO);
    if (::tcsetattr(STDIN_FILENO, TCSANOW, &current) != 0)
    {
        return EOF;
    }
    const int value = ::getchar();
    ::tcsetattr(STDIN_FILENO, TCSANOW, &previous);
    return value;
#else
    return EOF;
#endif
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

#ifdef CSYSTEM_SHARED_IDENTITY
// 首次并发查询通过 CAS 选定同一个身份，任何查询线程都可以把它发布到登记目录。
static std::atomic<uint64_t> s_selectedProcessIdentity(0);
// 指向已写完并关闭的临时文件；任一线程均可把它改名。零表示可以提交新草稿。
static std::atomic<uint64_t> s_processIdentityDraft(0);
// 完整登记成功后才缓存非零值，后续查询只需读取一次。
static std::atomic<uint64_t> s_publishedProcessIdentity(0);

uint64_t CSystem::mobileSelfIdentity()
{
    const uint64_t published = s_publishedProcessIdentity.load(std::memory_order_acquire);
    if (published != 0)
    {
        return published;
    }
    try
    {
        uint64_t draft = s_processIdentityDraft.load(std::memory_order_acquire);
        if (draft == 0)
        {
            uint64_t attempt = 0;
            if (s_processDirectoryState.load(std::memory_order_acquire) == 0 ||
                !secureRandomBytes(reinterpret_cast<uint8_t*>(&attempt), sizeof(attempt)) || attempt == 0)
            {
                return s_publishedProcessIdentity.load(std::memory_order_acquire);
            }
            uint64_t identity = 0;
            if (s_selectedProcessIdentity.compare_exchange_strong(identity, attempt, std::memory_order_relaxed))
            {
                identity = attempt;
            }
            if (!stageProcessIdentity(identity, attempt, draft))
            {
                return s_publishedProcessIdentity.load(std::memory_order_acquire);
            }
        }
        const uint64_t identity = s_selectedProcessIdentity.load(std::memory_order_relaxed);
        if (s_publishedProcessIdentity.load(std::memory_order_acquire) != 0)
        {
            return identity;
        }
        if (!publishProcessIdentity(draft))
        {
            // 草稿可能已由另一个线程改名，核实最终记录后即可完成登记。
            uint64_t recorded = 0;
            if (!readProcessIdentity(currentProcessPid(), recorded) || recorded != identity)
            {
                s_processIdentityDraft.compare_exchange_strong(draft, 0,
                    std::memory_order_release, std::memory_order_relaxed);
                return s_publishedProcessIdentity.load(std::memory_order_acquire);
            }
        }
        s_publishedProcessIdentity.store(identity, std::memory_order_release);
        return identity;
    }
    catch (...)
    {
        return s_publishedProcessIdentity.load(std::memory_order_acquire);
    }
}
#endif

#if defined(__linux__)
/** 从同一次proc stat快照确认整个线程组退出，不能只看主线程的僵尸状态。
@param [in] line /proc/PID/stat完整记录；comm允许空格及括号
@return 仅Z/X且字段20明确为1时true；缺字段或仍有其他线程时false
*/
bool CSystem::linuxProcessStatExited(const std::string& line)
{
    size_t cursor = line.rfind(')');
    if (cursor == std::string::npos)
    {
        return false;
    }
    ++cursor;
    for (int32_t field = 3; field <= 20; ++field)
    {
        cursor = line.find_first_not_of(' ', cursor);
        if (cursor == std::string::npos)
        {
            return false;
        }
        const size_t end = line.find(' ', cursor);
        if (end == std::string::npos)
        {
            return false;
        }
        if (field == 3 && (end != cursor + 1 || (line[cursor] != 'Z' && line[cursor] != 'X')))
        {
            return false;
        }
        // 线程组首线程pthread_exit后仍可能为Z，直到最后一个工作线程退出才只剩首线程。
        // 不把0、截短或异常字段当作死亡；无法确认时交给kill(pid, 0)的ESRCH兜底。
        if (field == 20)
        {
            return end == cursor + 1 && line[cursor] == '1';
        }
        cursor = end + 1;
    }
    return false;
}
#endif

bool CSystem::plainDirectory(const std::string& path)
{
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesA(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    struct stat value;
    if (lstat(path.c_str(), &value) != 0) { return false; }
    if (S_ISDIR(value.st_mode)) { return true; }
    errno = ENOTDIR;
    return false;
#else
    return false;
#endif
}

bool CSystem::plainFile(const std::string& path)
{
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesA(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0;
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    struct stat value;
    return lstat(path.c_str(), &value) == 0 && S_ISREG(value.st_mode);
#else
    return false;
#endif
}

bool CSystem::equalFiles(const std::string& first, const std::string& second)
{
    std::ifstream a(first.c_str(), std::ios::binary), b(second.c_str(), std::ios::binary);
    if (!a.good() || !b.good())
    {
        return false;
    }
    char left[65536], right[65536];
    do
    {
        a.read(left, sizeof(left));
        b.read(right, sizeof(right));
        if (a.gcount() != b.gcount() || std::memcmp(left, right, static_cast<size_t>(a.gcount())) != 0)
        {
            return false;
        }
    } while (a.gcount() != 0);
    return a.eof() && b.eof() && !a.bad() && !b.bad();
}

bool CSystem::copyFileMetadata(const std::string& source, const std::string& destination)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA attributes = {};
    if (!GetFileAttributesExA(source.c_str(), GetFileExInfoStandard, &attributes))
    {
        return false;
    }
    HANDLE handle = CreateFileA(destination.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    const bool result = SetFileTime(handle, &attributes.ftCreationTime, &attributes.ftLastAccessTime, &attributes.ftLastWriteTime) != FALSE;
    CloseHandle(handle);
    return result;
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    struct stat attributes;
    if (stat(source.c_str(), &attributes) != 0)
    {
        return false;
    }
#ifdef __APPLE__
    const struct timespec times[] = {attributes.st_atimespec, attributes.st_mtimespec};
    if (__builtin_available(macOS 10.13, iOS 11.0, *))
    {
        return ::utimensat(AT_FDCWD, destination.c_str(), times, 0) == 0;
    }
    // 较早的 Apple 目标按属性位的顺序传入修改时间、访问时间。
    struct attrlist fields = {};
    fields.bitmapcount = ATTR_BIT_MAP_COUNT;
    fields.commonattr = ATTR_CMN_MODTIME | ATTR_CMN_ACCTIME;
    struct timespec ordered[] = {attributes.st_mtimespec, attributes.st_atimespec};
    return ::setattrlist(destination.c_str(), &fields, ordered, sizeof(ordered), 0) == 0;
#else
    const struct timespec times[] = {attributes.st_atim, attributes.st_mtim};
    return ::utimensat(AT_FDCWD, destination.c_str(), times, 0) == 0;
#endif
#else
    return false;
#endif
}

bool CSystem::migrateFile(const std::string& source, const std::string& destination, std::string& errorText)
{
    if (!plainFile(source) || (CSystem::DirOrFileExist(destination) && !plainFile(destination)))
    {
        errorText = "Migration encountered a linked or non-file entry";
        return false;
    }
    if (CSystem::DirOrFileExist(destination))
    {
        if (!equalFiles(source, destination))
        {
            errorText = "Migration destination has different content: " + destination;
            return false;
        }
        if (!copyFileMetadata(source, destination))
        {
            errorText = "Migration cannot preserve file times: " + destination;
            return false;
        }
    }
    else
    {
        const std::string temporary = destination + ".migration_" + CSystem::uuid(0);
        if (CSystem::DirOrFileExist(temporary))
        {
            errorText = "Migration temporary path already exists";
            return false;
        }
        bool copied = false;
        {
            std::ifstream input(source.c_str(), std::ios::binary);
            std::ofstream output(temporary.c_str(), std::ios::binary | std::ios::trunc);
            char buffer[65536];
            while (input.good() && output.good())
            {
                input.read(buffer, sizeof(buffer));
                output.write(buffer, input.gcount());
            }
            output.flush();
            copied = input.eof() && !input.bad() && output.good();
            output.close();
            copied = copied && !output.fail();
        }
        bool committed = false;
        if (copied && equalFiles(source, temporary) && copyFileMetadata(source, temporary))
        {
#ifdef _WIN32
            committed = MoveFileExA(temporary.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
            committed = link(temporary.c_str(), destination.c_str()) == 0;
#endif
        }
        CSystem::deleteFile(temporary.c_str());
        if (!committed)
        {
            errorText = "Migration copy or verified commit failed: " + destination;
            return false;
        }
    }
    if (!CSystem::deleteFile(source.c_str()))
    {
        errorText = "Verified destination saved but source could not be removed: " + source;
        return false;
    }
    return true;
}

bool CSystem::migrateTree(const std::string& source, const std::string& destination, std::string& errorText)
{
    if (!CSystem::createDirectories(destination))
    {
        errorText = "Cannot create plain migration destination";
        return false;
    }
    std::vector<std::string> names;
#ifdef _WIN32
    WIN32_FIND_DATAA info;
    HANDLE search = FindFirstFileA(nativeChildPath(source, "*").c_str(), &info);
    if (search == INVALID_HANDLE_VALUE)
    {
        errorText = "Cannot enumerate migration source";
        return false;
    }
    const auto closeSearch = [](void* handle) { ::FindClose(handle); };
    std::unique_ptr<void, decltype(closeSearch)> searchGuard(search, closeSearch);
    do
    {
        const std::string name(info.cFileName);
        if (name != "." && name != "..")
        {
            names.push_back(name);
        }
    } while (FindNextFileA(search, &info));
    const DWORD enumerationError = GetLastError();
    searchGuard.reset();
    if (enumerationError != ERROR_NO_MORE_FILES)
    {
        errorText = "Migration enumeration failed";
        return false;
    }
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    DIR* directory = opendir(source.c_str());
    if (directory == nullptr)
    {
        errorText = "Cannot enumerate migration source";
        return false;
    }
    std::unique_ptr<DIR, int (*)(DIR*)> search(directory, ::closedir);
    for (;;)
    {
        errno = 0;
        struct dirent* entry = ::readdir(directory);
        if (entry == nullptr)
        {
            if (errno != 0)
            {
                errorText = "Migration enumeration failed";
                return false;
            }
            break;
        }
        const std::string name(entry->d_name);
        if (name != "." && name != "..")
        {
            names.push_back(name);
        }
    }
    search.reset();
#else
    errorText = "Directory migration is unsupported on this platform";
    return false;
#endif
    for (size_t i = 0; i < names.size(); ++i)
    {
        const std::string from = nativeChildPath(source, names[i]), to = nativeChildPath(destination, names[i]);
        if (!(plainDirectory(from) ? migrateTree(from, to, errorText) : migrateFile(from, to, errorText)))
        {
            return false;
        }
    }
#ifdef _WIN32
    const bool removed = RemoveDirectoryA(source.c_str()) != FALSE;
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    const bool removed = rmdir(source.c_str()) == 0;
#else
    const bool removed = false;
#endif
    if (!removed)
    {
        errorText = "Cannot remove migrated empty source directory";
    }
    return removed;
}

/** 保存文件操作错误，成功由各方法清零
@param [out] error 可空的系统错误输出
@param [in] value Win32错误或errno
@return false
*/
bool CSystem::systemFileFailure(uint32_t* error, uint32_t value)
{
    if (error)
    {
        *error = value;
    }
    return false;
}

/** 检查原生句柄的数值范围，避免POSIX宽整数被截断为另一个fd
@param [in] handle 原生句柄
@return 是否有效数值
*/
bool CSystem::isSystemFileHandle(intptr_t handle)
{
#ifdef _WIN32
    return handle != 0 && handle != -1;
#else
    return handle >= 0 && handle <= INT_MAX;
#endif
}

/** 只接纳可寻址普通文件
@param [in] handle 已打开句柄
@param [out] error 可空系统错误
@return 是否适用
*/
bool CSystem::validateSystemFileHandle(intptr_t handle, uint32_t* error)
{
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION information = {};
    if (!GetFileInformationByHandle(reinterpret_cast<HANDLE>(handle), &information))
    {
        return systemFileFailure(error, GetLastError());
    }
    if ((information.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
        GetFileType(reinterpret_cast<HANDLE>(handle)) != FILE_TYPE_DISK)
    {
        return systemFileFailure(error, ERROR_INVALID_DATA);
    }
#else
    struct stat information = {};
    if (fstat(static_cast<int>(handle), &information) != 0)
    {
        return systemFileFailure(error, errno);
    }
    if (!S_ISREG(information.st_mode) || information.st_size < 0)
    {
        return systemFileFailure(error, EINVAL);
    }
#endif
    return true;
}

#if defined(_WIN32)
uint32_t CSystem::startOwnedProcess(const std::string& executable, const std::vector<std::string>& arguments,
    const std::string& output, uint32_t& pid, uint64_t& monitor, bool breakaway)
{
    pid = 0;
    monitor = 0;
    if (executable.empty() || arguments.size() > 64 || executable.find('\0') != std::string::npos)
    {
        return 87;
    }
    std::wstring path = utf8PathToWide(executable);
    // 规范化的普通UNC使用斜杠，CreateProcessW需要可执行文件的本机拼写；参数仍保留原文。
    if (path.compare(0, 2, L"//") == 0 && path.compare(0, 4, L"//?/") != 0 && path.compare(0, 4, L"//./") != 0)
    {
        std::replace(path.begin(), path.end(), L'/', L'\\');
    }
    if (path.size() > 32750)
    {
        return ERROR_INVALID_PARAMETER;
    }
    if (path.empty() || path.find(L'"') != std::wstring::npos ||
        !((path.size() > 2 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) ||
            (path.size() > 2 && path[0] == L'\\' && path[1] == L'\\'))) { return ERROR_INVALID_PARAMETER; }
    std::wstring command = L"\"" + path + L"\"";
    for (const std::string& argument : arguments)
    {
        if (argument.find('\0') != std::string::npos || argument.size() > 32760)
        {
            return ERROR_INVALID_PARAMETER;
        }
        const std::wstring wide = utf8PathToWide(argument);
        if (!argument.empty() && wide.empty())
        {
            return ERROR_INVALID_PARAMETER;
        }
        command += L" \"";
        size_t slashes = 0;
        for (wchar_t byte : wide)
        {
            if (byte == L'\\')
            {
                ++slashes;
                continue;
            }
            command.append(slashes * (byte == L'"' ? 2 : 1), L'\\');
            slashes = 0;
            if (byte == L'"')
            {
                command += L'\\';
            }
            command += byte;
        }
        command.append(slashes * 2, L'\\');
        command += L'"';
        if (command.size() > 32760)
        {
            return ERROR_INVALID_PARAMETER;
        }
    }
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    const std::wstring directory = utf8PathToWide(GetName(executable, 4));
    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = output.empty() ? sizeof(STARTUPINFOW) : sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESHOWWINDOW;
    startup.StartupInfo.wShowWindow = SW_HIDE;
    HANDLE outputFile = INVALID_HANDLE_VALUE;
    HANDLE inputFile = INVALID_HANDLE_VALUE;
    HANDLE inherited[2] = {};
    std::vector<uint8_t> attributes;
    DWORD error = ERROR_SUCCESS;
    bool attributeReady = false;
    if (!output.empty())
    {
        const std::wstring destination = utf8PathToWide(output);
        if (destination.empty() || destination.size() > 32750 || output.find('\0') != std::string::npos ||
            !((destination.size() > 2 && destination[1] == L':' && (destination[2] == L'\\' || destination[2] == L'/')) ||
                (destination.size() > 2 && destination[0] == L'\\' && destination[1] == L'\\')))
        {
            return ERROR_INVALID_PARAMETER;
        }
        SECURITY_ATTRIBUTES security = {};
        security.nLength = sizeof(security);
        security.bInheritHandle = TRUE;
        outputFile = CreateFileW(destination.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &security, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (outputFile == INVALID_HANDLE_VALUE)
        {
            return GetLastError();
        }
        inputFile = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (inputFile == INVALID_HANDLE_VALUE)
        {
            error = GetLastError();
        }
        SIZE_T required = 0;
        if (error == ERROR_SUCCESS)
        {
            InitializeProcThreadAttributeList(nullptr, 1, 0, &required);
            try
            {
                attributes.resize(required);
            }
            catch (const std::bad_alloc&)
            {
                error = ERROR_NOT_ENOUGH_MEMORY;
            }
        }
        if (error == ERROR_SUCCESS)
        {
            startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
            attributeReady = InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &required) != FALSE;
            if (!attributeReady)
            {
                error = GetLastError();
            }
        }
        if (error == ERROR_SUCCESS)
        {
            inherited[0] = outputFile;
            inherited[1] = inputFile;
            if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                inherited, sizeof(inherited), nullptr, nullptr)) { error = GetLastError(); }
            startup.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdOutput = outputFile;
            startup.StartupInfo.hStdError = outputFile;
            startup.StartupInfo.hStdInput = inputFile;
        }
    }
    PROCESS_INFORMATION process = {};
    if (error == ERROR_SUCCESS && !CreateProcessW(path.c_str(), buffer.data(), nullptr, nullptr, !output.empty(),
        CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | (breakaway ? CREATE_BREAKAWAY_FROM_JOB : 0) |
            (output.empty() ? 0 : EXTENDED_STARTUPINFO_PRESENT),
        nullptr, directory.c_str(), &startup.StartupInfo, &process)) { error = GetLastError(); }
    if (attributeReady)
    {
        DeleteProcThreadAttributeList(startup.lpAttributeList);
    }
    if (outputFile != INVALID_HANDLE_VALUE)
    {
        CloseHandle(outputFile);
    }
    if (inputFile != INVALID_HANDLE_VALUE)
    {
        CloseHandle(inputFile);
    }
    if (error != ERROR_SUCCESS)
    {
        return error;
    }
    CloseHandle(process.hThread);
    pid = process.dwProcessId;
    monitor = reinterpret_cast<uintptr_t>(process.hProcess);
    return ERROR_SUCCESS;
}
#endif // CSYSTEM_PLATFORM_CAPABILITY

std::wstring CSystem::utf8PathToWide(const std::string& text)
{
    try
    {
#ifdef _WIN32
        if (text.empty() || text.size() > static_cast<size_t>(INT32_MAX))
        {
            return L"";
        }
        const int32_t count = static_cast<int32_t>(text.size());
        const int32_t required = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count, nullptr, 0);
        if (required <= 0)
        {
            return L"";
        }
        std::wstring result(static_cast<size_t>(required), L'\0');
        if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count, &result[0], required) != required)
        {
            return L"";
        }
        return result;
#elif defined(__unix__) || defined(__APPLE__)
        std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
        return converter.from_bytes(text);
#else
        return L"";
#endif
    }
    catch (...)
    {
        return L"";
    }
}

#ifdef CSYSTEM_SHARED_IDENTITY
std::string& CSystem::processDirectory()
{
    static std::string s_directory;
    return s_directory;
}

#ifndef _WIN32
int CSystem::openProcessDirectory(const std::string& directory)
{
    if (directory.empty() || directory[0] != '/' || directory.find('\0') != std::string::npos)
    {
        return -1;
    }
    const int descriptor = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0)
    {
        return -1;
    }
    struct stat information = {};
    if (::fstat(descriptor, &information) != 0 || !S_ISDIR(information.st_mode) || information.st_uid != ::geteuid())
    {
        ::close(descriptor);
        return -1;
    }
    return descriptor;
}
#endif

bool CSystem::stageProcessIdentity(uint64_t identity, uint64_t attempt, uint64_t& draft)
{
    // 每次尝试单独写入八字节身份。关闭之前不向其他线程公布文件名。
    const std::string name = "m_P2I" + std::to_string(currentProcessPid());
    const std::string temporary = name + "." + std::to_string(attempt) + ".tmp";
    s_processDirectoryState.store(2, std::memory_order_release);
#ifdef _WIN32
    const std::wstring staging = utf8PathToWide(joinPath(processDirectory(), temporary));
    if (staging.empty())
    {
        return false;
    }
    HANDLE file = ::CreateFileW(staging.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    DWORD written = 0;
    bool success = ::WriteFile(file, &identity, sizeof(identity), &written, nullptr) != FALSE && written == sizeof(identity);
    if (!::CloseHandle(file))
    {
        success = false;
    }
#else
    const int directory = openProcessDirectory(processDirectory());
    if (directory < 0)
    {
        return false;
    }
    const int descriptor = ::openat(directory, temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (descriptor < 0)
    {
        ::close(directory);
        return false;
    }
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&identity);
    size_t offset = 0;
    while (offset < sizeof(identity))
    {
        const ssize_t written = ::write(descriptor, bytes + offset, sizeof(identity) - offset);
        if (written < 0 && errno == EINTR)
        {
            continue;
        }
        if (written <= 0)
        {
            break;
        }
        offset += static_cast<size_t>(written);
    }
    bool success = offset == sizeof(identity);
    if (::close(descriptor) != 0)
    {
        success = false;
    }
#endif
    draft = 0;
    if (success && s_processIdentityDraft.compare_exchange_strong(draft, attempt,
        std::memory_order_acq_rel, std::memory_order_acquire))
    {
        draft = attempt;
    }
    else
    {
#ifdef _WIN32
        ::DeleteFileW(staging.c_str());
#else
        ::unlinkat(directory, temporary.c_str(), 0);
#endif
    }
#ifndef _WIN32
    ::close(directory);
#endif
    return success;
}

bool CSystem::publishProcessIdentity(uint64_t draft)
{
    const std::string name = "m_P2I" + std::to_string(currentProcessPid());
    const std::string temporary = name + "." + std::to_string(draft) + ".tmp";
#ifdef _WIN32
    const std::wstring staging = utf8PathToWide(joinPath(processDirectory(), temporary));
    const std::wstring path = utf8PathToWide(joinPath(processDirectory(), name));
    const bool success = ::MoveFileExW(staging.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
    if (!success)
    {
        ::DeleteFileW(staging.c_str());
    }
#else
    const int directory = openProcessDirectory(processDirectory());
    if (directory < 0)
    {
        return false;
    }
    const bool success = ::renameat(directory, temporary.c_str(), directory, name.c_str()) == 0;
    if (!success)
    {
        ::unlinkat(directory, temporary.c_str(), 0);
    }
    ::close(directory);
#endif
    return success;
}

bool CSystem::readProcessIdentity(uint32_t processId, uint64_t& identity)
{
    identity = 0;
    const std::string name = "m_P2I" + std::to_string(processId);
#ifdef _WIN32
    const std::wstring path = utf8PathToWide(joinPath(processDirectory(), name));
    if (path.empty())
    {
        return false;
    }
    HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION information = {};
    DWORD received = 0;
    const bool success = ::GetFileInformationByHandle(file, &information) != FALSE &&
        (information.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0 &&
        information.nFileSizeHigh == 0 && information.nFileSizeLow == sizeof(identity) &&
        ::ReadFile(file, &identity, sizeof(identity), &received, nullptr) != FALSE && received == sizeof(identity);
    ::CloseHandle(file);
#else
    const int directory = openProcessDirectory(processDirectory());
    if (directory < 0)
    {
        return false;
    }
    const int descriptor = ::openat(directory, name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    ::close(directory);
    if (descriptor < 0)
    {
        return false;
    }
    struct stat information = {};
    const bool valid = ::fstat(descriptor, &information) == 0 && S_ISREG(information.st_mode) &&
        information.st_uid == ::geteuid() && information.st_size == sizeof(identity);
    size_t offset = 0;
    uint8_t* bytes = reinterpret_cast<uint8_t*>(&identity);
    while (valid && offset < sizeof(identity))
    {
        const ssize_t received = ::read(descriptor, bytes + offset, sizeof(identity) - offset);
        if (received < 0 && errno == EINTR)
        {
            continue;
        }
        if (received <= 0)
        {
            break;
        }
        offset += static_cast<size_t>(received);
    }
    const bool success = valid && offset == sizeof(identity);
    ::close(descriptor);
#endif
    if (!success)
    {
        identity = 0;
    }
    return success && identity != 0;
}
#endif
#endif // CSYSTEM_NATIVE_API

CSystemThreadPriorityResult CSystem::setThreadPriority(std::thread& thread, int32_t relative, int32_t& nativeError)
{
    nativeError = 0;
    if (!thread.joinable() || relative < -2 || relative > 2)
    {
        return CSystemThreadPriorityInvalid;
    }
    try
    {
#ifdef _WIN32
        const int levels[] = {THREAD_PRIORITY_IDLE, THREAD_PRIORITY_BELOW_NORMAL, THREAD_PRIORITY_NORMAL,
            THREAD_PRIORITY_ABOVE_NORMAL, THREAD_PRIORITY_HIGHEST};
        if (!SetThreadPriority(thread.native_handle(), levels[relative + 2]))
        {
            nativeError = static_cast<int32_t>(GetLastError());
            return CSystemThreadPriorityFailed;
        }
#elif defined(__EMSCRIPTEN__)
        return CSystemThreadPriorityUnsupported;
#else
        if (relative < 0)
        {
            return CSystemThreadPriorityUnsupported;
        }
        const int policy = relative == 0 ? SCHED_OTHER : SCHED_RR;
        sched_param parameter = {};
        if (relative > 0)
        {
            const int minimum = sched_get_priority_min(policy);
            if (minimum < 0)
            {
                nativeError = errno;
                return CSystemThreadPriorityFailed;
            }
            const int maximum = sched_get_priority_max(policy);
            if (maximum < minimum)
            {
                nativeError = errno;
                return CSystemThreadPriorityFailed;
            }
            parameter.sched_priority = relative == 1 ? minimum : minimum + (maximum - minimum) / 2;
        }
        nativeError = pthread_setschedparam(thread.native_handle(), policy, &parameter);
        if (nativeError != 0)
        {
            return CSystemThreadPriorityFailed;
        }
#endif
        return CSystemThreadPriorityApplied;
    }
    catch (const std::system_error& error)
    {
        nativeError = error.code().value();
        return CSystemThreadPriorityFailed;
    }
    catch (...)
    {
        return CSystemThreadPriorityFailed;
    }
}

// 使用示例：在本翻译单元末尾启用以下 main，单独构建控制台程序
// #include <cstdio>
// #include <ctime>
//
// int main(int argc, char** argv)
// {
//     std::vector<std::string> args;
//     if (!CSystem::commandArguments(argc, argv, args))
//     {
//         return 1;
//     }
//     const auto begin = CSystem::GetHighTickCount();
//     const std::string leaf = CSystem::ensureFileExtension("session", ".txt");
//     const std::string example = CSystem::joinPath("logs", leaf);
//     // 路径可在文件创建前固定下来。Wasm 返回虚拟文件系统中的绝对路径。
//     const std::string absolute = CSystem::absolutePath(example);
//     if (absolute.empty())
//     {
//         return 1;
//     }
//     std::printf("log path=%s\n", absolute.c_str());
//     std::printf("%s %s %s\n", CSystem::timetToStr(std::time(nullptr), false).c_str(),
//         CSystem::GetName(example, 1).c_str(), CSystem::GetName(example, 2).c_str());
//     int** counts = CSystem::CreateDyadicArray<int>(2, 3);
//     if (counts == nullptr)
//     {
//         return 2;
//     }
//     counts[0][0] = argc;
//     CSystem::DestroyDyadicArray(counts, 2);
//     bool valid = true;
// #if CSYSTEM_HAS_NATIVE_API
//     const uint32_t pid = CSystem::currentProcessPid();
//     const std::string unique = CSystem::uuid(0);
//     const std::string repository = CSystem::GetEnvironment("XUEYELINGSHUANG");
//     std::printf("user directory=%s repository=%s\n", CSystem::GetSystemTempPath().c_str(), repository.c_str());
//     const std::string directory = CSystem::joinPath(".", "csdemo_" + unique);
//     if (unique.empty() || CSystem::DirOrFileExist(directory) || !CSystem::CreateDir(directory))
//     {
//         return 3;
//     }
//     const std::string pending = CSystem::absolutePath(CSystem::joinPath(directory, "pending.bin"));
//     const std::string committed = CSystem::joinPath(directory, "committed.bin");
//     intptr_t durable = CSystem::createDurableFile(pending);
//     valid = durable != -1;
//     if (valid)
//     {
//         const uint8_t record[] = {'r', 'e', 'a', 'd', 'y'};
//         const bool saved = CSystem::writeFileHandle(durable, 0, record, sizeof(record)) &&
//             CSystem::syncDurableFile(durable);
//         const bool closed = CSystem::closeFileHandle(&durable);
//         valid = saved && closed && CSystem::movePathIfAbsent(pending, committed);
// #ifndef _WIN32
//         valid = valid && CSystem::syncParentDirectory(committed);
// #endif
//         CSystem::deleteFile(committed.c_str());
//         CSystem::deleteFile(pending.c_str());
//     }
//     const std::string first = CSystem::joinPath(directory, "draft.txt");
//     const std::string target = CSystem::joinPath(directory, leaf);
//     const uint8_t text[] = {'l', 'o', 'g'};
//     intptr_t writer = CSystem::openFileHandle(first.c_str(), 2);
//     if (writer != -1)
//     {
//         const std::string opened = CSystem::canonicalPath(first);
//         std::printf("opened file=%s\n", opened.c_str());
//         valid = !opened.empty() && valid;
//     }
//     intptr_t duplicate = CSystem::duplicateFileHandle(writer);
//     uint64_t size = 0;
//     uint8_t readback[3] = {};
//     uint32_t received = 0;
//     valid = valid && writer != -1 && duplicate != -1 && CSystem::writeFileHandle(writer, 0, text, 3) &&
//         CSystem::flushFileHandle(writer) && CSystem::fileHandleSize(duplicate, &size) && size == 3 &&
//         CSystem::readFileHandle(duplicate, 0, readback, 3, &received) && received == 3 &&
//         std::memcmp(readback, text, sizeof(text)) == 0 && CSystem::resizeFileHandle(writer, 3);
//     CSystem::closeFileHandle(&duplicate);
//     CSystem::closeFileHandle(&writer);
//     if (valid)
//     {
//         valid = CSystem::publishFileUtf8(first.c_str(), target.c_str()) && CSystem::plainFileUtf8(target);
//     }
//     uint64_t stamp = 0;
//     if (valid)
//     {
//         valid = CSystem::fileStampUtf8(target, &size, &stamp) && CSystem::readFile(target) == "log" &&
//             CSystem::isPathWithin(target, directory) && CSystem::findFilePath(directory, 1, leaf).size() == 1;
//     }
//     std::printf("directory=%s utf8=%s\n", CSystem::canonicalPath(directory).c_str(), CSystem::canonicalPathUtf8(directory).c_str());
//     // 示例目录名只含 ASCII，可直接构造对应的宽路径。
//     const std::wstring wideDirectory(directory.begin(), directory.end());
//     const std::wstring draft = wideDirectory + L"/private.tmp";
//     const std::wstring published = wideDirectory + L"/private.bin";
//     const std::wstring wideTarget(target.begin(), target.end());
//     const uint8_t replacement[] = {'n', 'e', 'w'};
//     std::string openError;
//     FILE* privateFile = CSystem::openPrivateBinaryOutputFile(draft, &openError);
//     if (privateFile)
//     {
//         const bool written = CSystem::writeBinaryOutputFile(privateFile, replacement, sizeof(replacement)) &&
//             CSystem::flushBinaryOutputFile(privateFile);
//         const bool closed = CSystem::closeBinaryOutputFile(privateFile);
//         std::vector<uint8_t> content;
//         valid = written && closed && CSystem::installFileIfAbsent(draft, published) &&
//             CSystem::replaceFile(published, wideTarget) &&
//             CSystem::readBinaryFile(wideTarget, sizeof(replacement), content) &&
//             content == std::vector<uint8_t>(replacement, replacement + sizeof(replacement)) && valid;
//         CSystem::deleteFile(draft);
//         CSystem::deleteFile(published);
//     }
//     else
//     {
//         std::fprintf(stderr, "%s\n", openError.c_str());
//         valid = false;
//     }
//     const std::string second = CSystem::joinPath(directory, "copy.txt");
//     CSystem::saveFile("demo", second);
//     CSystem::OutputVector(std::vector<std::string>(1, " ready"), second);
//     std::map<std::string, std::string> properties;
//     properties["role"] = "worker";
//     CSystem::OutputMap(properties, second);
//     valid = CSystem::readFile(second) == "demo ready\n[role] = worker\n" && valid;
//     const std::string renamed = CSystem::joinPath(directory, "renamed.txt");
//     if (CSystem::rename(second, renamed))
//     {
// #ifdef _WIN32
//         const std::string source = CSystem::canonicalPath(renamed);
//         const std::string destination = CSystem::canonicalPath(second, false);
//         valid = CSystem::ShellCopy(source.c_str(), destination.c_str()) && valid;
// #endif
//         CSystem::deleteFile(renamed.c_str());
//     }
//     else
//     {
//         valid = false;
//     }
//     CSystem::deleteFile(first.c_str());
//     CSystem::deleteFile(second.c_str());
//     CSystem::deleteFile(target.c_str());
//     valid = CSystem::DestroyDir(directory) && valid;
//     uint8_t nonce[16] = {};
//     valid = CSystem::secureRandomBytes(nonce, 8) && CSystem::secureRandomBytesCallback(nullptr, nonce + 8, 8) == 0 && valid;
//     std::printf("pid=%u thread=%u bits=%d cores=%d tick=%u\n", pid, CSystem::SystemThreadId(), CSystem::GetSystemBits(),
//         CSystem::GetCPUCoreCount(), CSystem::GetTickCount());
//     std::printf("host=%s user=%s exe=%s directory=%s file=%s utf8=%s\n",
//         CSystem::getComputerName().c_str(), CSystem::GetSysUserName().c_str(), CSystem::GetCurrentExeName().c_str(),
//         CSystem::GetCurrentExePath().c_str(), CSystem::GetCurrentExeFullName().c_str(), CSystem::currentExecutablePathUtf8().c_str());
//     uint64_t identity = 0;
//     CSystem::processIdentity(pid, identity);
//     uint64_t physical = 0, available = 0, virtualSpace = 0;
//     if (CSystem::queryMemoryAvailability(physical, available, virtualSpace))
//     {
//         std::printf("available bytes=%llu monotonic ms=%llu\n", static_cast<unsigned long long>(available),
//             static_cast<unsigned long long>(CSystem::monotonicMilliseconds()));
//     }
//     CSystem::Sleep(1);
//     CSystem::sleepPrecise(1);
// #if CSYSTEM_HAS_DESKTOP_API
//     std::printf("CPU frequency %.3f GHz\n", CSystem::GetCPUSpeedGHz());
//     std::vector<uint64_t> lease;
//     const std::string role = "CSystemDemo." + unique;
//     if (CSystem::acquireProcessLease(role, false, 0, lease) == 1)
//     {
//         valid = CSystem::setProcessLeaseReady(lease, true) && CSystem::isProcessLeaseReady(role, pid) &&
//             !CSystem::processLeaseStopRequested(lease) && valid;
//         CSystem::releaseProcessLease(lease);
// #ifndef _WIN32
//         CSystem::deleteFile(("/tmp/xyls." + role + ".lease").c_str());
//         CSystem::deleteFile(("/tmp/xyls." + role + ".ready." + std::to_string(pid)).c_str());
// #endif
//     }
//     else
//     {
//         valid = false;
//     }
// #endif
// #ifdef _WIN32
//     uint64_t monitor = CSystem::openProcessMonitor(pid);
//     uint64_t privateBytes = 0, resident = 0, cpu = 0;
//     uint32_t handles = 0, threads = 0;
//     if (monitor != 0)
//     {
//         int32_t exitCode = 0;
//         if (CSystem::queryProcessResources(monitor, privateBytes, resident, cpu, handles, threads))
//         {
//             std::printf("working set=%llu bytes threads=%u\n", static_cast<unsigned long long>(resident), threads);
//         }
//         valid = CSystem::pollProcessMonitor(monitor, exitCode) == 0 && valid;
//         CSystem::closeProcessMonitor(monitor);
//     }
//     RECT screen = CSystem::rectValid(CSystem::GetWindowResolution());
//     const RECT taskbar = CSystem::GetTaskbarRect();
//     const std::string componentDir = CSystem::GetRegOcxPath("00021400-0000-0000-C000-000000000046");
//     std::printf("Shell Link component directory=%s\n", componentDir.c_str());
//     const POINT corner = CSystem::taskbarRightBottomPoint();
//     const POINT center = CSystem::screenCenterPoint();
//     std::printf("screen=%ldx%ld center=%ld,%ld taskbar=%ld,%ld corner=%ld,%ld visible=%d\n",
//         screen.right, screen.bottom, center.x, center.y, taskbar.left, taskbar.top, corner.x, corner.y, CSystem::GetVisibleHeight());
//     const auto cameras = CSystem::allCameraName();
//     const auto devices = CSystem::allDeviceInfo();
//     std::printf("cameras=%u device groups=%u\n", static_cast<unsigned>(cameras.size()), static_cast<unsigned>(devices.size()));
//     const std::string processFile = CSystem::processName(pid);
//     const auto matching = CSystem::processPid(processFile);
//     std::printf("process=%s matching=%u\n", processFile.c_str(), static_cast<unsigned>(matching.size()));
//     const std::wstring executable = CSystem::processNameW(pid);
//     std::printf("processes=%u modules=%u first=%u version=%d\n",
//         static_cast<unsigned>(CSystem::processPid(executable).size()), static_cast<unsigned>(CSystem::processMountDll(pid).size()),
//         CSystem::processFirstPid(executable), CSystem::GetSystemVersionNum());
//     std::printf("module=%s console=%p window=%p visible=%p\n", CSystem::GetCurrentDllPath().c_str(),
//         static_cast<void*>(CSystem::GetConsoleHwnd()), static_cast<void*>(CSystem::GetHwndByProcessId(pid)),
//         static_cast<void*>(CSystem::findVisibleWindowByProcessId(pid)));
//     std::printf("session=%s args=%u memory=%llu\n", CSystem::GetEnvironment("SESSIONNAME").c_str(),
//         static_cast<unsigned>(CSystem::exeParam(argc, argv).size()), static_cast<unsigned long long>(CSystem::currentMemory()));
// #endif
// #endif
//     const auto end = CSystem::GetHighTickCount();
//     std::printf("elapsed ms=%d us=%d ns=%lld (now %d/%d/%lld)\n", CSystem::GetMilliRunTime(end, begin),
//         CSystem::GetMicroRunTime(end, begin), static_cast<long long>(CSystem::GetNanoRunTime(end, begin)),
//         CSystem::GetHighTickCountMilliRunTime(begin), CSystem::GetHighTickCountMicroRunTime(begin),
//         static_cast<long long>(CSystem::GetHighTickCountNanoRunTime(begin)));
//     return valid ? 0 : 4;
// }