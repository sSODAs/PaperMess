#include "app/Entry.h"
#include "diagnostics/ImageTransformTest.h"
#include "app/AppContext.h"
#include "render/SharedGpuRenderer.h"
#include "workspace/WorkspaceStore.h"
#include "ui/ModernPanel.h"
#include "platform/windows/Registry.h"

int RunGpuLifecycleStressTest();
int RunSchedulerLifecycleStressTest();

LRESULT CALLBACK ControllerProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    // Hidden top-level controller receives the Windows logoff/shutdown broadcast.
    if (message == WM_QUERYENDSESSION)
        return TRUE;
    if (message == WM_ENDSESSION)
    {
        if (wParam)
        {
            Sidebar::FinishNoteName(true);
            if (!SaveWorkspace())
                OutputDebugStringW(L"PaperMess: final session save failed.\n");
        }
        return 0;
    }
    if (message == DesktopLayers::MESSAGE)
    {
        DesktopLayers::Apply();
        WindowAttachments::Apply();
        return 0;
    }
    if (message == WM_TIMER && wParam == WorkspaceStore::TIMER)
    {
        // Explorer may not have finished starting when a logon shortcut runs.
        static HWND lastShell = nullptr;
        const HWND shell = GetShellWindow();
        if (shell && shell != lastShell)
            RequestDesktopLayout();
        lastShell = shell;
        WindowAttachments::Apply(); // Low-rate recovery if a WinEvent was missed.
        if (!AutoSaveWorkspace())
            OutputDebugStringW(L"PaperMess: auto-save failed.\n");
        RefreshSidebar();
        return 0;
    }
    if (message == WM_HOTKEY)
    {
        const HWND creationHost = wParam == HOTKEY_NEW ? WindowAttachments::ForegroundHost() : nullptr;

        if (g_activeEditor)
            EndInlineEdit(*g_activeEditor);

        switch (wParam)
        {
        case HOTKEY_HIDE:
            ToggleVisibility();
            break;

        case HOTKEY_PASS:
            ToggleClickThrough();
            break;

        case HOTKEY_NEW:
            HideFormatPanel();
            if (g_hidden)
                ToggleVisibility();

            CreateNote(creationHost);
            break;

        case HOTKEY_EXIT:
            DestroyWindow(hwnd);
            break;
        }

        return 0;
    }

    if (message == WM_DESTROY)
    {
        ShutdownRenderScheduler();
        WindowAttachments::Stop();
        DesktopLayers::Stop();
        KillTimer(hwnd, WorkspaceStore::TIMER);
        UnregisterHotKey(hwnd, HOTKEY_HIDE);
        UnregisterHotKey(hwnd, HOTKEY_PASS);
        UnregisterHotKey(hwnd, HOTKEY_EXIT);
        UnregisterHotKey(hwnd, HOTKEY_NEW);

        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(
        hwnd,
        message,
        wParam,
        lParam);
}

// --------------------------------------------------
// Application entry (called by the thin exe launcher in main.cpp)
// --------------------------------------------------

int PaperMessRun(
    HINSTANCE instance,
    PWSTR commandLine)
{
    g_instance = instance;

    SetProcessDPIAware();

    WNDCLASSW noteClass{};
    noteClass.style = CS_DBLCLKS;
    noteClass.lpfnWndProc = NoteProc;
    noteClass.hInstance = instance;
    noteClass.lpszClassName = NOTE_CLASS;
    noteClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);

    if (!RegisterClassW(&noteClass))
        return 1;

    WNDCLASSW controllerClass{};
    controllerClass.lpfnWndProc = ControllerProc;
    controllerClass.hInstance = instance;
    controllerClass.lpszClassName = CONTROLLER_CLASS;

    if (!RegisterClassW(&controllerClass))
        return 1;

    WNDCLASSW panelClass{};
    panelClass.lpfnWndProc = FormatPanelProc;
    panelClass.hInstance = instance;
    panelClass.lpszClassName = FORMAT_PANEL_CLASS;
    panelClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);

    if (!RegisterClassW(&panelClass))
        return 1;

    // Release thread-pool waits and D3D objects before DLL teardown, including
    // diagnostic early returns. The normal path shuts down before UI teardown.
    struct DiagnosticCleanup
    {
        bool active = true;
        ~DiagnosticCleanup()
        {
            if (active)
            {
                ShutdownRenderScheduler();
                SharedGpu::Shutdown();
            }
        }
    } cleanup;
    bool automaticStartup = false;
    const std::wstring args = commandLine ? commandLine : L"";
    const auto first = args.find_first_not_of(L" \t\r\n");
    const auto last = args.find_last_not_of(L" \t\r\n");

    if (first != std::wstring::npos)
    {
        const auto mode = args.substr(first, last - first + 1);
        automaticStartup = mode == L"--startup";
        if (mode == L"--cpu-renderer")
            SharedGpu::enabled = false;
        if (mode == L"--image-transform-test")
            return RunImageTransformTest();
        if (mode == L"--gpu-render-test")
            return RunGpuRenderTest();
        if (mode == L"--gpu-lifecycle-stress")
            return RunGpuLifecycleStressTest();
        if (mode == L"--scheduler-lifecycle-stress")
            return RunSchedulerLifecycleStressTest();
        if (mode == L"--startup-restore-test")
            return RunStartupRestoreTest();
        if (mode == L"--crash-test-writer")
            return RunCrashRecoveryTest(true);
        if (mode == L"--crash-test-verify")
            return RunCrashRecoveryTest(false);
        if (mode == L"--benchmark" || mode == L"--benchmark-cache" || mode == L"--benchmark-scheduler")
            return RunPerformanceBaseline(true, L"outputs/performance_scheduler.csv");
        if (mode == L"--benchmark-interaction")
            return RunInteractionBenchmark();
        if (mode == L"--benchmark-uncached")
            return RunPerformanceBaseline(false, L"outputs/performance_scheduler_uncached.csv");
        if (mode == L"--render-cache-test")
            return RunRenderCacheTest();
        if (mode == L"--interaction-polish-test")
            return RunInteractionPolishTest();
        if (mode == L"--render-scheduler-test")
            return RunSchedulerTest();
        if (mode == L"--view-lifecycle-test")
            return RunViewLifecycleTest();
        if (mode == L"--lazy-resource-test")
            return RunLazyResourceTest();
        if (mode == L"--window-attachment-test")
            return RunWindowAttachmentTest();
    }

    cleanup.active = false;
    // Keep one normal instance per interactive Windows session. Synthetic tests
    // return above, without opening the production workspace or acquiring this lock.
    HANDLE instanceHandle = CreateMutexW(nullptr, FALSE, L"Local\\PaperMess.Workspace.v1");
    const DWORD mutexError = GetLastError();
    if (!instanceHandle)
        return 1;
    struct InstanceGuard
    {
        HANDLE h;
        ~InstanceGuard() { CloseHandle(h); }
    } instanceGuard{instanceHandle};
    if (mutexError == ERROR_ALREADY_EXISTS)
        return 0;

    // Start with Windows. Only the real instance gets here (tests and duplicate
    // launches returned above). Re-registering also repairs a stale path after the
    // exe is moved. A user who turned it off in Task Manager stays off: that choice
    // lives in StartupApproved, which this does not touch.
    if (!StartupRegistration::IsEnabled() && !StartupRegistration::Enable())
        OutputDebugStringW(L"PaperMess: could not register for startup.\n");

    HWND controller = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        CONTROLLER_CLASS,
        L"PaperMess Controller",
        WS_POPUP, // deliberately hidden, but not HWND_MESSAGE (shutdown broadcasts)
        0, 0, 0, 0,
        nullptr,
        nullptr,
        instance,
        nullptr);

    if (!controller)
        return 1;

    constexpr UINT modifiers =
        MOD_CONTROL |
        MOD_ALT |
        MOD_NOREPEAT;

    bool hideRegistered =
        RegisterHotKey(controller, HOTKEY_HIDE, modifiers, 'H');

    bool passRegistered =
        RegisterHotKey(controller, HOTKEY_PASS, modifiers, 'P');

    bool exitRegistered =
        RegisterHotKey(controller, HOTKEY_EXIT, modifiers, 'Q');

    bool newRegistered =
        RegisterHotKey(controller, HOTKEY_NEW, modifiers, 'N');

    if (!hideRegistered ||
        !passRegistered ||
        !exitRegistered ||
        !newRegistered)
    {
        MessageBoxW(
            nullptr,
            L"Unable to register global hotkeys.",
            L"PaperMess",
            MB_OK | MB_ICONERROR);

        DestroyWindow(controller);
        return 1;
    }

    DesktopLayers::Start(controller);
    WindowAttachments::Start();
    WorkspaceStore::Start(!automaticStartup);
    if (!Sidebar::Start())
        MessageBoxW(nullptr, L"Sidebar unavailable. Your notes are retained.", L"PaperMess", MB_OK | MB_ICONWARNING);
    if (WorkspaceStore::enabled)
    {
        if (!SaveWorkspace())
            OutputDebugStringW(L"PaperMess: initial workspace save failed.\n");
        if (!SetTimer(controller, WorkspaceStore::TIMER, WorkspaceStore::INTERVAL_MS, nullptr))
            MessageBoxW(nullptr, L"Auto-save timer failed. Workspace will still be saved on normal exit.", L"PaperMess", MB_OK | MB_ICONWARNING);
    }

    MSG message{};
    BOOL result = 0;

    while ((result = GetMessageW(
                &message,
                nullptr,
                0,
                0)) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    Sidebar::FinishNoteName(true);
    if (!SaveWorkspace())
        MessageBoxW(nullptr, L"Unable to save workspace. The last valid saved version is retained where possible.", L"PaperMess", MB_OK | MB_ICONWARNING);
    Sidebar::Stop();
    HideFormatPanel();

    for (auto &note : g_notes)
    {
        if (IsWindow(note->hwnd))
            DestroyWindow(note->hwnd);
    }

    g_notes.clear();
    SharedGpu::Shutdown();

    if (IsWindow(g_formatPanel))
        DestroyWindow(g_formatPanel);

    if (IsWindow(controller))
        DestroyWindow(controller);

    if (g_rotateCursor)
        DestroyCursor(g_rotateCursor);

    return result == -1 ? 1 : 0;
}
