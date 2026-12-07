#include "SplitViewerTestNativeHelper.h"
#include "../../SplitViewer/SplitViewer/SplitViewerPlatform.h"
#include <QtTest/QtTest>
#ifdef Q_OS_WIN
#include "SplitViewerHarnessTests.h"
#include <cstring>
#include <exception>
#endif

#ifdef Q_OS_WIN
LRESULT CALLBACK SplitViewerTestNativeHelper::splitViewerNativeFixtureProc(
    HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    HWND video = static_cast<HWND>(GetPropW(hwnd, L"SplitViewerVideoSurface"));
    if (message == WM_CREATE)
    {
        video = CreateWindowExW(WS_EX_CLIENTEDGE, L"STATIC", L"video surface", WS_CHILD | WS_VISIBLE | SS_CENTER, 0, 0,
            1, 1, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        SetPropW(hwnd, L"SplitViewerVideoSurface", video);
        return 0;
    }
    if (message == WM_SIZE)
    {
        if (video)
        {
            MoveWindow(video, 0, 0, (std::max)(1, static_cast<int>(LOWORD(lParam))),
                (std::max)(1, static_cast<int>(HIWORD(lParam))), TRUE);
        }
        return 0;
    }
    if (message == WM_LBUTTONDBLCLK)
    {
        // 模拟LumaPlayer自身的双击全屏：若SplitViewer没有先拦截，
        // 这个窗口会脱离容器，回归用例即可捕获该回归。
        SetParent(hwnd, nullptr);
        ShowWindow(hwnd, SW_MAXIMIZE);
        return 0;
    }
    if (message == WM_NCDESTROY)
    {
        if (video)
        {
            RemovePropW(hwnd, L"SplitViewerVideoSurface");
            DestroyWindow(video);
        }
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool SplitViewerTestNativeHelper::splitViewerNativeVideoFills(HWND parent)
{
    const HWND video = static_cast<HWND>(GetPropW(parent, L"SplitViewerVideoSurface"));
    if (!IsWindow(parent) || !IsWindow(video))
    {
        return false;
    }
    RECT parentClient = {0};
    RECT videoRect = {0};
    if (!GetClientRect(parent, &parentClient) || !GetWindowRect(video, &videoRect))
    {
        return false;
    }
    POINT points[2] = {{videoRect.left, videoRect.top}, {videoRect.right, videoRect.bottom}};
    MapWindowPoints(nullptr, parent, points, 2);
    return points[0].x == parentClient.left && points[0].y == parentClient.top && points[1].x == parentClient.right &&
        points[1].y == parentClient.bottom;
}

bool SplitViewerTestNativeHelper::nativeDrag(const QPoint& from, const QPoint& to)
{
    SetCursorPos(from.x(), from.y());
    QTest::qWait(20);
    INPUT input = {0};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    const bool down = SendInput(1, &input, sizeof(input)) == 1;
    QTest::qWait(20);
    SetCursorPos(to.x(), to.y());
    QTest::qWait(20);
    input.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    const bool up = SendInput(1, &input, sizeof(input)) == 1;
    QTest::qWait(80);
    return down && up;
}

bool SplitViewerTestNativeHelper::nativeDoubleClick(const QPoint& point)
{
    SetCursorPos(point.x(), point.y());
    for (int i = 0; i < 2; ++i)
    {
        INPUT input = {0};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        const bool down = SendInput(1, &input, sizeof(input)) == 1;
        QTest::qWait(70);
        input.mi.dwFlags = MOUSEEVENTF_LEFTUP;
        const bool up = SendInput(1, &input, sizeof(input)) == 1;
        if (!down || !up)
        {
            return false;
        }
        if (i == 0)
        {
            QTest::qWait(80);
        }
    }
    QTest::qWait(100);
    return true;
}

bool SplitViewerTestNativeHelper::nativePlayerClick(HWND player, const QPoint& point)
{
    const POINT screenPoint = {point.x(), point.y()};
    HWND target = WindowFromPoint(screenPoint);
    while (target && target != player)
    {
        target = GetParent(target);
    }
    if (target != player)
    {
        return false;
    }
    SetCursorPos(point.x(), point.y());
    INPUT input = {0};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    const bool down = SendInput(1, &input, sizeof(input)) == 1;
    QTest::qWait(30);
    input.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    const bool up = SendInput(1, &input, sizeof(input)) == 1;
    // SendInput queues the release. Pump it before a caller teleports the
    // cursor with SetCursorPos, which can otherwise overtake that release
    // and make the low-level hook observe a drag instead of a single click.
    QTest::qWait(30);
    return up && down;
}
#endif
#ifdef Q_OS_WIN
void SplitViewerGatewayFixture::trial()
{
    // 快照保存原始类型和字节。仅恢复仍等于本次试运行写入值的项。
    const QString app = m_bin.absoluteFilePath("SplitViewer1.1.exe");
    QVector<QStringList> fields;
    fields << (QStringList() << ".sv" << "" << "SplitViewer.sv")
        << (QStringList() << ".sv" << "Content Type" << "image/png")
        << (QStringList() << ".sv" << "PerceivedType" << "image")
        << (QStringList() << ".sv\\PersistentHandler" << "" << "{098f2470-bae0-11cd-b579-08002b30bfeb}")
        << (QStringList() << "SplitViewer.sv" << "" << "SplitViewer configuration")
        << (QStringList() << "SplitViewer.sv\\DefaultIcon" << "" << app + ",0")
        << (QStringList() << "SplitViewer.sv\\shell\\open\\command" << "" << "\"" + app + "\" \"%1\"");
    const QStringList associationTypes = QStringList() << ".sv" << "SplitViewer.sv";
    for (const QString& type : associationTypes)
    {
        fields << (QStringList() << type + "\\ShellEx\\{8895b1c6-b41f-4c1c-a562-0d564250836f}" << "" << "{d7ac9243-9d84-4498-8192-d7ad263b63c8}")
            << (QStringList() << type + "\\ShellEx\\{e357fccd-a995-4576-b01f-234630154e96}" << "" << "{C7657C4A-9F68-40fa-A4DF-96BC08EB3551}");
    }
    QVector<DWORD> types(fields.size(), REG_NONE);
    QVector<QByteArray> values(fields.size());
    QVector<bool> keys(fields.size(), false), present(fields.size(), false);
    for (int i = 0; i < fields.size(); ++i)
    {
        fields[i][0].prepend("Software\\Classes\\");
        HKEY key;
        LSTATUS rc = RegOpenKeyExW(HKEY_CURRENT_USER, fields[i][0].toStdWString().c_str(), 0, KEY_QUERY_VALUE, &key);
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) { continue; }
        require(rc == ERROR_SUCCESS, "Cannot snapshot association key");
        keys[i] = true;
        DWORD size = 0;
        const std::wstring name = fields[i][1].toStdWString();
        rc = RegQueryValueExW(key, name.c_str(), NULL, &types[i], NULL, &size);
        if (rc == ERROR_SUCCESS && size < INT_MAX)
        {
            present[i] = true;
            values[i].resize(size);
            rc = RegQueryValueExW(key, name.c_str(), NULL, &types[i], reinterpret_cast<BYTE*>(values[i].data()), &size);
        }
        RegCloseKey(key);
        require(rc == ERROR_FILE_NOT_FOUND || (present[i] && rc == ERROR_SUCCESS), "Cannot snapshot association value");
    }
    if (m_mode == "--offline-trial") { m_env.insert("SPLITVIEWER_ACCOUNT_ENABLED", "0"); }
    std::exception_ptr error;
    bool finished = false;
    try
    {
        QProcess& proc = launch("application", app, QStringList());
        finished = proc.waitForFinished(m_mode == "--offline-trial" ? -1 : 870000) && succeeded(proc);
    }
    catch (...) { error = std::current_exception(); }
    const auto proc = m_children.value("application");
    if (proc && proc->state() != QProcess::NotRunning) { proc->kill(); proc->waitForFinished(10000); }
    int restored = 0;
    bool restoredAll = true;
    for (int i = fields.size() - 1; i >= 0; --i)
    {
        const std::wstring path = fields[i][0].toStdWString(), name = fields[i][1].toStdWString();
        HKEY key;
        LSTATUS rc = RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key);
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) { continue; }
        if (rc != ERROR_SUCCESS) { restoredAll = false; continue; }
        const std::wstring expected = fields[i][2].toStdWString();
        DWORD type = REG_NONE, size = static_cast<DWORD>((expected.size() + 1) * sizeof(wchar_t));
        QByteArray current(size, 0);
        rc = RegQueryValueExW(key, name.c_str(), NULL, &type, reinterpret_cast<BYTE*>(current.data()), &size);
        const bool ours = rc == ERROR_SUCCESS && type == REG_SZ && size == static_cast<DWORD>(current.size()) &&
            std::memcmp(current.constData(), expected.c_str(), size) == 0;
        if (ours)
        {
            rc = present[i] ? RegSetValueExW(key, name.c_str(), 0, types[i],
                reinterpret_cast<const BYTE*>(values[i].constData()), values[i].size()) : RegDeleteValueW(key, name.c_str());
            if (rc == ERROR_SUCCESS) { ++restored; } else { restoredAll = false; }
        }
        DWORD subkeys = 0, count = 0;
        const bool empty = ours && !keys[i] && RegQueryInfoKeyW(key, NULL, NULL, NULL, &subkeys, NULL, NULL,
            &count, NULL, NULL, NULL, NULL) == ERROR_SUCCESS && !count && !subkeys;
        RegCloseKey(key);
        if (empty) { RegDeleteKeyW(HKEY_CURRENT_USER, path.c_str()); }
    }
    m_result["associationValuesRestored"] = restored;
    m_result["manualTrialOnly"] = true;
    if (error) { std::rethrow_exception(error); }
    require(finished && restoredAll, "Trial exit or file association restore failed");
}
#endif
