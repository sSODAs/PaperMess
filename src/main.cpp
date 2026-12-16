#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "resource.h"
#include "PaperRotation.h"

// --------------------------------------------------
// Configuration
// --------------------------------------------------

constexpr int WIDTH  = 280;
constexpr int HEIGHT = 250;
constexpr int MARGIN = 12;

constexpr int HOTKEY_HIDE = 1;
constexpr int HOTKEY_PASS = 2;
constexpr int HOTKEY_EXIT = 3;
constexpr int HOTKEY_NEW  = 4;

constexpr int MENU_EDIT   = 100;
constexpr int MENU_NEW    = 101;
constexpr int MENU_DELETE = 102;
constexpr int MENU_RESET_ROTATION = 103;
constexpr int MENU_COLOR  = 200;

constexpr wchar_t NOTE_CLASS[] =
    L"PaperMessNote";

constexpr wchar_t CONTROLLER_CLASS[] =
    L"PaperMessController";

// --------------------------------------------------
// Paper palette
// --------------------------------------------------

struct PaperColor
{
    const wchar_t* name;
    uint32_t body;
    uint32_t adhesive;
};

constexpr PaperColor PALETTE[] = {
    { L"Yellow", 0xFFFFE99D, 0xFFF3DB86 },
    { L"Pink",   0xFFF2C2CE, 0xFFE0A8B6 },
    { L"Blue",   0xFFBDD9EF, 0xFFA5C2DC },
    { L"Green",  0xFFCCE2B3, 0xFFB2CA99 },
    { L"White",  0xFFF2EFE5, 0xFFDFDBD0 }
};

constexpr int COLOR_COUNT = 5;

// --------------------------------------------------
// Note model
// --------------------------------------------------

struct Note
{
    HWND hwnd = nullptr;

    std::wstring text =
        L"New note";

    int colorIndex = 0;

    bool dragging = false;
    bool rotating = false;

    double angle = 0.0;
    double rotationStart = 0.0;
    double cursorStart = 0.0;

    POINT dragOffset{};
};

HINSTANCE g_instance = nullptr;

std::vector<std::unique_ptr<Note>> g_notes;

bool g_hidden = false;
bool g_clickThrough = false;
bool g_editing = false;

// --------------------------------------------------
// Forward declarations
// --------------------------------------------------

void CreateNote();
void DeleteNote(Note* note);
void EditNote(Note& note);
void ShowNoteMenu(Note& note);

// --------------------------------------------------
// Rendering
// --------------------------------------------------

bool RenderNote(const Note& note)
{
    HDC screenDC = GetDC(nullptr);

    if (!screenDC)
        return false;

    HDC memoryDC = CreateCompatibleDC(screenDC);

    if (!memoryDC)
    {
        ReleaseDC(nullptr, screenDC);
        return false;
    }

    BITMAPINFO info{};

    info.bmiHeader.biSize =
        sizeof(BITMAPINFOHEADER);

    info.bmiHeader.biWidth = WIDTH;
    info.bmiHeader.biHeight = -HEIGHT;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;

    HBITMAP bitmap = CreateDIBSection(
        screenDC,
        &info,
        DIB_RGB_COLORS,
        &bits,
        nullptr,
        0
    );

    if (!bitmap || !bits)
    {
        if (bitmap)
            DeleteObject(bitmap);

        DeleteDC(memoryDC);
        ReleaseDC(nullptr, screenDC);

        return false;
    }

    HGDIOBJ oldBitmap =
        SelectObject(memoryDC, bitmap);

    auto* pixels =
        static_cast<uint32_t*>(bits);

    const PaperColor& paper =
        PALETTE[note.colorIndex];

    // Draw the paper and transparent margin.

    for (int y = 0; y < HEIGHT; ++y)
    {
        for (int x = 0; x < WIDTH; ++x)
        {
            bool inside =
                x >= MARGIN &&
                x < WIDTH - MARGIN &&
                y >= MARGIN &&
                y < HEIGHT - MARGIN;

            uint32_t color = 0x00000000;

            if (inside)
            {
                color = paper.body;

                if (y < MARGIN + 30)
                    color = paper.adhesive;
            }

            pixels[y * WIDTH + x] = color;
        }
    }

    // Render note content.

    HFONT font = CreateFontW(
        -20, 0, 0, 0,
        FW_NORMAL,
        FALSE, FALSE, FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,
        DEFAULT_PITCH,
        L"Segoe UI"
    );

    HGDIOBJ oldFont = nullptr;

    if (font)
        oldFont = SelectObject(memoryDC, font);

    SetBkMode(memoryDC, TRANSPARENT);
    SetTextColor(memoryDC, RGB(65, 55, 42));

    RECT textRect{
        MARGIN + 16,
        MARGIN + 42,
        WIDTH - MARGIN - 16,
        HEIGHT - MARGIN - 12
    };

    DrawTextW(
        memoryDC,
        note.text.c_str(),
        -1,
        &textRect,
        DT_LEFT |
        DT_TOP |
        DT_WORDBREAK |
        DT_EDITCONTROL |
        DT_NOPREFIX
    );

    GdiFlush();

    // Restore alpha after GDI rendering.

    for (int y = MARGIN;
         y < HEIGHT - MARGIN; ++y)
    {
        for (int x = MARGIN;
             x < WIDTH - MARGIN; ++x)
        {
            pixels[y * WIDTH + x] |= 0xFF000000;
        }
    }

    BOOL result = PaperRotation::Present(
        note.hwnd,
        screenDC,
        pixels,
        WIDTH,
        HEIGHT,
        note.angle
    );

    if (font)
    {
        SelectObject(memoryDC, oldFont);
        DeleteObject(font);
    }

    SelectObject(memoryDC, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(memoryDC);
    ReleaseDC(nullptr, screenDC);

    return result != FALSE;
}

// --------------------------------------------------
// Window stacking
// --------------------------------------------------

void BringNoteToFront(Note& note)
{
    SetWindowPos(
        note.hwnd,
        HWND_TOPMOST,
        0, 0, 0, 0,
        SWP_NOMOVE |
        SWP_NOSIZE |
        SWP_NOACTIVATE
    );
}

// --------------------------------------------------
// Text editor
// --------------------------------------------------

INT_PTR CALLBACK EditorProc(
    HWND dialog,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    if (message == WM_INITDIALOG)
    {
        auto* note =
            reinterpret_cast<Note*>(lParam);

        SetWindowLongPtrW(
            dialog,
            DWLP_USER,
            reinterpret_cast<LONG_PTR>(note)
        );

        SetDlgItemTextW(
            dialog,
            IDC_NOTE_TEXT,
            note->text.c_str()
        );

        SendDlgItemMessageW(
            dialog,
            IDC_NOTE_TEXT,
            EM_SETLIMITTEXT,
            4096,
            0
        );

        return TRUE;
    }

    if (message == WM_COMMAND)
    {
        switch (LOWORD(wParam))
        {
            case IDOK:
            {
                auto* note =
                    reinterpret_cast<Note*>(
                        GetWindowLongPtrW(
                            dialog,
                            DWLP_USER
                        )
                    );

                HWND edit = GetDlgItem(
                    dialog,
                    IDC_NOTE_TEXT
                );

                int length =
                    GetWindowTextLengthW(edit);

                std::wstring text(
                    length + 1,
                    L'\0'
                );

                int copied = GetWindowTextW(
                    edit,
                    text.data(),
                    length + 1
                );

                text.resize(copied);

                if (note)
                    note->text = std::move(text);

                EndDialog(dialog, IDOK);

                return TRUE;
            }

            case IDCANCEL:
                EndDialog(dialog, IDCANCEL);
                return TRUE;
        }
    }

    if (message == WM_CLOSE)
    {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }

    return FALSE;
}

void EditNote(Note& note)
{
    if (g_editing)
        return;

    BringNoteToFront(note);

    g_editing = true;

    INT_PTR result = DialogBoxParamW(
        g_instance,
        MAKEINTRESOURCEW(IDD_NOTE_EDITOR),
        note.hwnd,
        EditorProc,
        reinterpret_cast<LPARAM>(&note)
    );

    g_editing = false;

    if (result == IDOK)
        RenderNote(note);

    if (result == -1)
    {
        MessageBoxW(
            note.hwnd,
            L"Unable to open note editor.",
            L"PaperMess",
            MB_OK | MB_ICONERROR
        );
    }
}

// --------------------------------------------------
// Context menu
// --------------------------------------------------

void ShowNoteMenu(Note& note)
{
    if (g_editing)
        return;

    BringNoteToFront(note);

    HMENU menu = CreatePopupMenu();
    HMENU colors = CreatePopupMenu();

    if (!menu || !colors)
    {
        if (menu) DestroyMenu(menu);
        if (colors) DestroyMenu(colors);
        return;
    }

    AppendMenuW(
        menu, MF_STRING,
        MENU_EDIT, L"Edit note"
    );

    AppendMenuW(
        menu, MF_STRING,
        MENU_NEW, L"New note"
    );

    for (int i = 0; i < COLOR_COUNT; ++i)
    {
        UINT flags = MF_STRING;

        if (i == note.colorIndex)
            flags |= MF_CHECKED;

        AppendMenuW(
            colors,
            flags,
            MENU_COLOR + i,
            PALETTE[i].name
        );
    }

    AppendMenuW(
        menu,
        MF_POPUP,
        reinterpret_cast<UINT_PTR>(colors),
        L"Paper color"
    );

    AppendMenuW(
        menu, MF_STRING,
        MENU_RESET_ROTATION, L"Reset rotation"
    );

    AppendMenuW(
        menu, MF_SEPARATOR, 0, nullptr
    );

    AppendMenuW(
        menu, MF_STRING,
        MENU_DELETE, L"Delete note"
    );

    POINT cursor{};
    GetCursorPos(&cursor);

    SetForegroundWindow(note.hwnd);

    // Block global operations while the menu is open.
    g_editing = true;

    UINT command = TrackPopupMenu(
        menu,
        TPM_RETURNCMD |
        TPM_NONOTIFY |
        TPM_RIGHTBUTTON,
        cursor.x,
        cursor.y,
        0,
        note.hwnd,
        nullptr
    );

    g_editing = false;

    DestroyMenu(menu);

    PostMessageW(note.hwnd, WM_NULL, 0, 0);

    if (command == MENU_EDIT)
    {
        EditNote(note);
    }
    else if (command == MENU_NEW)
    {
        CreateNote();
    }
    else if (command == MENU_RESET_ROTATION)
    {
        double previous = note.angle;
        note.angle = 0.0;

        if (!RenderNote(note))
            note.angle = previous;
    }
    else if (command == MENU_DELETE)
    {
        DeleteNote(&note);
    }
    else if (
        command >= MENU_COLOR &&
        command < MENU_COLOR + COLOR_COUNT)
    {
        note.colorIndex =
            command - MENU_COLOR;

        RenderNote(note);
    }
}

// --------------------------------------------------
// Note window procedure
// --------------------------------------------------

LRESULT CALLBACK NoteProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    if (message == WM_NCCREATE)
    {
        auto* create =
            reinterpret_cast<CREATESTRUCTW*>(
                lParam
            );

        auto* note =
            static_cast<Note*>(
                create->lpCreateParams
            );

        SetWindowLongPtrW(
            hwnd,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(note)
        );
    }

    auto* note =
        reinterpret_cast<Note*>(
            GetWindowLongPtrW(
                hwnd,
                GWLP_USERDATA
            )
        );

    if (!note)
    {
        return DefWindowProcW(
            hwnd, message, wParam, lParam
        );
    }

    switch (message)
    {
        case WM_LBUTTONDOWN:
        {
            if (g_editing)
                return 0;

            BringNoteToFront(*note);

            POINT cursor{};
            RECT window{};

            GetCursorPos(&cursor);
            GetWindowRect(hwnd, &window);

            note->dragOffset.x =
                cursor.x - window.left;

            note->dragOffset.y =
                cursor.y - window.top;

            note->rotating = (wParam & MK_SHIFT) != 0;
            note->dragging = !note->rotating;

            if (note->rotating)
            {
                double cx =
                    (window.left + window.right) * 0.5;

                double cy =
                    (window.top + window.bottom) * 0.5;

                double dx = cursor.x - cx;
                double dy = cursor.y - cy;

                if (dx * dx + dy * dy < 144.0)
                {
                    note->rotating = false;
                    return 0;
                }

                note->rotationStart = note->angle;

                note->cursorStart =
                    std::atan2(dy, dx);
            }

            SetCapture(hwnd);

            return 0;
        }

        case WM_MOUSEMOVE:
        {
            if (note->rotating)
            {
                POINT cursor{};
                RECT window{};

                GetCursorPos(&cursor);
                GetWindowRect(hwnd, &window);

                double cx =
                    (window.left + window.right) * 0.5;

                double cy =
                    (window.top + window.bottom) * 0.5;

                double dx = cursor.x - cx;
                double dy = cursor.y - cy;

                if (dx * dx + dy * dy >= 144.0)
                {
                    double current =
                        std::atan2(dy, dx);

                    double next = std::remainder(
                        note->rotationStart +
                        current -
                        note->cursorStart,
                        2.0 * PAPER_PI
                    );

                    double delta = std::remainder(
                        next - note->angle,
                        2.0 * PAPER_PI
                    );

                    if (std::abs(delta) > 0.001)
                    {
                        double previous = note->angle;
                        note->angle = next;

                        if (!RenderNote(*note))
                            note->angle = previous;
                    }
                }

                return 0;
            }

            if (note->dragging)
            {
                POINT cursor{};
                GetCursorPos(&cursor);

                SetWindowPos(
                    hwnd,
                    HWND_TOPMOST,
                    cursor.x - note->dragOffset.x,
                    cursor.y - note->dragOffset.y,
                    0, 0,
                    SWP_NOSIZE |
                    SWP_NOACTIVATE
                );
            }

            return 0;
        }

        case WM_LBUTTONUP:
        {
            note->dragging = false;
            note->rotating = false;

            if (GetCapture() == hwnd)
                ReleaseCapture();

            return 0;
        }

        case WM_LBUTTONDBLCLK:
        {
            note->dragging = false;
            note->rotating = false;

            if (GetCapture() == hwnd)
                ReleaseCapture();

            if (!(wParam & MK_SHIFT))
                EditNote(*note);

            return 0;
        }

        case WM_CAPTURECHANGED:
            note->dragging = false;
            note->rotating = false;
            return 0;

        case WM_CONTEXTMENU:
            ShowNoteMenu(*note);
            return 0;

        case WM_CLOSE:
            if (!g_editing)
                DeleteNote(note);

            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(
                hwnd,
                GWLP_USERDATA,
                0
            );
            break;
    }

    return DefWindowProcW(
        hwnd,
        message,
        wParam,
        lParam
    );
}

// --------------------------------------------------
// Note manager
// --------------------------------------------------

void CreateNote()
{
    auto note = std::make_unique<Note>();

    note->colorIndex =
        static_cast<int>(
            g_notes.size() % COLOR_COUNT
        );

    if (g_notes.empty())
    {
        note->text =
            L"PaperMess\n\n"
            L"Double click to edit.\n"
            L"Right click for options.\n\n"
            L"Ctrl + Alt + N";
    }

    POINT position{};
    GetCursorPos(&position);

    position.x += 20;
    position.y += 20;

    HMONITOR monitor = MonitorFromPoint(
        position,
        MONITOR_DEFAULTTONEAREST
    );

    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(MONITORINFO);

    if (GetMonitorInfoW(
        monitor, &monitorInfo))
    {
        RECT work = monitorInfo.rcWork;

        position.x = std::clamp(
            position.x,
            work.left,
            std::max(
                work.left,
                work.right - WIDTH
            )
        );

        position.y = std::clamp(
            position.y,
            work.top,
            std::max(
                work.top,
                work.bottom - HEIGHT
            )
        );
    }

    DWORD style =
        WS_EX_LAYERED |
        WS_EX_TOPMOST |
        WS_EX_TOOLWINDOW;

    if (g_clickThrough)
        style |= WS_EX_TRANSPARENT;

    note->hwnd = CreateWindowExW(
        style,
        NOTE_CLASS,
        L"PaperMess Note",
        WS_POPUP,
        position.x - (PAPER_CANVAS - WIDTH) / 2,
        position.y - (PAPER_CANVAS - HEIGHT) / 2,
        PAPER_CANVAS,
        PAPER_CANVAS,
        nullptr,
        nullptr,
        g_instance,
        note.get()
    );

    if (!note->hwnd)
    {
        MessageBoxW(
            nullptr,
            L"Unable to create note.",
            L"PaperMess",
            MB_OK | MB_ICONERROR
        );

        return;
    }

    if (!RenderNote(*note))
    {
        DestroyWindow(note->hwnd);

        MessageBoxW(
            nullptr,
            L"Unable to render note.",
            L"PaperMess",
            MB_OK | MB_ICONERROR
        );

        return;
    }

    HWND hwnd = note->hwnd;

    g_notes.push_back(std::move(note));

    if (!g_hidden)
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
}

void DeleteNote(Note* note)
{
    auto it = std::find_if(
        g_notes.begin(),
        g_notes.end(),
        [note](const auto& item)
        {
            return item.get() == note;
        }
    );

    if (it == g_notes.end())
        return;

    DestroyWindow((*it)->hwnd);

    g_notes.erase(it);
}

// --------------------------------------------------
// Global controls
// --------------------------------------------------

void ToggleVisibility()
{
    g_hidden = !g_hidden;

    if (GetCapture())
        ReleaseCapture();

    for (auto& note : g_notes)
    {
        note->dragging = false;
        note->rotating = false;

        ShowWindow(
            note->hwnd,
            g_hidden
                ? SW_HIDE
                : SW_SHOWNOACTIVATE
        );
    }
}

void ToggleClickThrough()
{
    g_clickThrough = !g_clickThrough;

    if (GetCapture())
        ReleaseCapture();

    for (auto& note : g_notes)
    {
        note->dragging = false;
        note->rotating = false;

        LONG_PTR style = GetWindowLongPtrW(
            note->hwnd,
            GWL_EXSTYLE
        );

        if (g_clickThrough)
            style |= WS_EX_TRANSPARENT;
        else
            style &= ~WS_EX_TRANSPARENT;

        SetWindowLongPtrW(
            note->hwnd,
            GWL_EXSTYLE,
            style
        );

        SetWindowPos(
            note->hwnd,
            nullptr,
            0, 0, 0, 0,
            SWP_NOMOVE |
            SWP_NOSIZE |
            SWP_NOZORDER |
            SWP_NOACTIVATE |
            SWP_FRAMECHANGED
        );
    }
}

// --------------------------------------------------
// Application controller
// --------------------------------------------------

LRESULT CALLBACK ControllerProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    if (message == WM_HOTKEY)
    {
        if (g_editing)
            return 0;

        switch (wParam)
        {
            case HOTKEY_HIDE:
                ToggleVisibility();
                break;

            case HOTKEY_PASS:
                ToggleClickThrough();
                break;

            case HOTKEY_NEW:
                if (g_hidden)
                    ToggleVisibility();

                CreateNote();
                break;

            case HOTKEY_EXIT:
                DestroyWindow(hwnd);
                break;
        }

        return 0;
    }

    if (message == WM_DESTROY)
    {
        UnregisterHotKey(hwnd, HOTKEY_HIDE);
        UnregisterHotKey(hwnd, HOTKEY_PASS);
        UnregisterHotKey(hwnd, HOTKEY_EXIT);
        UnregisterHotKey(hwnd, HOTKEY_NEW);

        PostQuitMessage(0);

        return 0;
    }

    return DefWindowProcW(
        hwnd, message, wParam, lParam
    );
}

// --------------------------------------------------
// Entry point
// --------------------------------------------------

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE,
    PWSTR,
    int)
{
    g_instance = instance;

    SetProcessDPIAware();

    WNDCLASSW noteClass{};

    noteClass.style = CS_DBLCLKS;
    noteClass.lpfnWndProc = NoteProc;
    noteClass.hInstance = instance;
    noteClass.lpszClassName = NOTE_CLASS;

    noteClass.hCursor = LoadCursorW(
        nullptr,
        IDC_ARROW
    );

    if (!RegisterClassW(&noteClass))
        return 1;

    WNDCLASSW controllerClass{};

    controllerClass.lpfnWndProc =
        ControllerProc;

    controllerClass.hInstance = instance;

    controllerClass.lpszClassName =
        CONTROLLER_CLASS;

    if (!RegisterClassW(&controllerClass))
        return 1;

    // Message-only window for global hotkeys.

    HWND controller = CreateWindowExW(
        0,
        CONTROLLER_CLASS,
        L"PaperMess Controller",
        0,
        0, 0, 0, 0,
        HWND_MESSAGE,
        nullptr,
        instance,
        nullptr
    );

    if (!controller)
        return 1;

    constexpr UINT modifiers =
        MOD_CONTROL |
        MOD_ALT |
        MOD_NOREPEAT;

    bool hideRegistered = RegisterHotKey(
        controller,
        HOTKEY_HIDE,
        modifiers,
        'H'
    );

    bool passRegistered = RegisterHotKey(
        controller,
        HOTKEY_PASS,
        modifiers,
        'P'
    );

    bool exitRegistered = RegisterHotKey(
        controller,
        HOTKEY_EXIT,
        modifiers,
        'Q'
    );

    bool newRegistered = RegisterHotKey(
        controller,
        HOTKEY_NEW,
        modifiers,
        'N'
    );

    if (!hideRegistered ||
        !passRegistered ||
        !exitRegistered ||
        !newRegistered)
    {
        MessageBoxW(
            nullptr,
            L"Unable to register global hotkeys.",
            L"PaperMess",
            MB_OK | MB_ICONERROR
        );

        DestroyWindow(controller);

        return 1;
    }

    CreateNote();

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

    for (auto& note : g_notes)
    {
        if (IsWindow(note->hwnd))
            DestroyWindow(note->hwnd);
    }

    g_notes.clear();

    if (IsWindow(controller))
        DestroyWindow(controller);

    return result == -1 ? 1 : 0;
}
