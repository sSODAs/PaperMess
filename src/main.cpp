#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "resource.h"
#include "PaperRotation.h"
#include "PaperMaterial.h"

// --------------------------------------------------
// Configuration
// --------------------------------------------------

constexpr int WIDTH  = 280;
constexpr int HEIGHT = 280;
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
    { L"Yellow", 0xFFE1F43B, 0xFFE1F43B },
    { L"Pink",   0xFFFFB5CF, 0xFFFFB5CF },
    { L"Blue",   0xFFB9DDF8, 0xFFB9DDF8 },
    { L"Green",  0xFFC4ECA2, 0xFFC4ECA2 },
    { L"White",  0xFFF7F5ED, 0xFFF7F5ED }
};

constexpr int COLOR_COUNT = 5;

// --------------------------------------------------
// Note model
// --------------------------------------------------

struct Note
{
    HWND hwnd = nullptr;
    HWND shadow = nullptr;
    bool shadowReady = false;

    std::wstring text;

    bool editing = false;
    bool selectAll = false;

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
Note* g_activeEditor = nullptr;

constexpr size_t MAX_NOTE_LENGTH = 4096;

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

void SyncShadow(Note& note)
{
    if (!note.shadow || !note.hwnd)
        return;

    if (!note.shadowReady ||
        !IsWindowVisible(note.hwnd))
    {
        ShowWindow(note.shadow, SW_HIDE);
        return;
    }

    RECT bounds{};

    if (!GetWindowRect(note.hwnd, &bounds))
        return;

    // Keep the shadow directly behind its paper.
    SetWindowPos(
        note.shadow,
        note.hwnd,
        bounds.left,
        bounds.top,
        bounds.right - bounds.left,
        bounds.bottom - bounds.top,
        SWP_NOACTIVATE |
        SWP_NOOWNERZORDER |
        SWP_SHOWWINDOW
    );
}

bool RenderNote(Note& note)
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
            pixels[y * WIDTH + x] =
                PaperMaterial::SurfacePixel(
                    paper.body,
                    x,
                    y,
                    WIDTH,
                    HEIGHT,
                    MARGIN
                );
        }
    }

    // Render note content.

    HFONT font = CreateFontW(
        -23, 0, 0, 0,
        FW_SEMIBOLD,
        FALSE, FALSE, FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,
        DEFAULT_PITCH,
        L"Segoe Print"
    );

    HGDIOBJ oldFont = nullptr;

    if (font)
        oldFont = SelectObject(memoryDC, font);

    SetBkMode(memoryDC, TRANSPARENT);
    SetTextColor(memoryDC, RGB(24, 24, 20));

    RECT textRect{
        MARGIN + 18,
        MARGIN + 22,
        WIDTH - MARGIN - 18,
        HEIGHT - MARGIN - 18
    };

    std::wstring displayText = note.text;

    if (note.editing)
    {
        if (note.selectAll)
        {
            SetBkMode(memoryDC, OPAQUE);
            SetBkColor(memoryDC, RGB(175, 199, 226));
        }
        else
        {
            displayText += L"|";
        }
    }

    DrawTextW(
        memoryDC,
        displayText.c_str(),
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

    if (result)
    {
        note.shadowReady =
            PaperMaterial::RenderShadow(
                note.shadow,
                screenDC,
                WIDTH,
                HEIGHT,
                MARGIN,
                note.angle
            );

        if (!note.shadowReady)
        {
            OutputDebugStringW(
                L"PaperMess: Shadow rendering failed.\n"
            );
        }

        SyncShadow(note);
    }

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

void EndInlineEdit(Note& note)
{
    if (!note.editing)
        return;

    note.editing = false;
    note.selectAll = false;

    if (g_activeEditor == &note)
        g_activeEditor = nullptr;

    RenderNote(note);
}

void EditNote(Note& note)
{
    if (g_editing || g_clickThrough)
        return;

    if (g_activeEditor &&
        g_activeEditor != &note)
    {
        EndInlineEdit(*g_activeEditor);
    }

    BringNoteToFront(note);

    SetForegroundWindow(note.hwnd);
    SetFocus(note.hwnd);

    if (GetFocus() != note.hwnd)
        return;

    g_activeEditor = &note;

    note.editing = true;
    note.selectAll = false;

    RenderNote(note);
}

void InsertNoteText(
    Note& note,
    const std::wstring& value)
{
    if (value.empty())
        return;

    if (note.selectAll)
    {
        note.text.clear();
        note.selectAll = false;
    }

    size_t available =
        MAX_NOTE_LENGTH - note.text.size();

    std::wstring input =
        value.substr(0, available);

    if (input.size() < value.size() &&
        !input.empty())
    {
        wchar_t last = input.back();

        if (last >= 0xD800 && last <= 0xDBFF)
            input.pop_back();
    }

    note.text += input;

    RenderNote(note);
}

void DeleteLastCharacter(Note& note)
{
    if (note.selectAll)
    {
        note.text.clear();
        note.selectAll = false;
    }
    else if (!note.text.empty())
    {
        wchar_t last = note.text.back();
        note.text.pop_back();

        // Keep UTF-16 surrogate pairs together.
        if (last >= 0xDC00 &&
            last <= 0xDFFF &&
            !note.text.empty())
        {
            wchar_t previous = note.text.back();

            if (previous >= 0xD800 &&
                previous <= 0xDBFF)
            {
                note.text.pop_back();
            }
        }
    }

    RenderNote(note);
}

void PasteNoteText(Note& note)
{
    if (!OpenClipboard(note.hwnd))
        return;

    std::wstring value;

    HANDLE handle =
        GetClipboardData(CF_UNICODETEXT);

    if (handle)
    {
        const wchar_t* data =
            static_cast<const wchar_t*>(
                GlobalLock(handle)
            );

        if (data)
        {
            size_t limit =
                GlobalSize(handle) /
                sizeof(wchar_t);

            for (size_t i = 0;
                 i < limit &&
                 data[i] != L'\0' &&
                 value.size() < MAX_NOTE_LENGTH;
                 ++i)
            {
                wchar_t ch = data[i];

                if (ch == L'\r')
                {
                    if (i + 1 < limit &&
                        data[i + 1] == L'\n')
                    {
                        ++i;
                    }

                    value.push_back(L'\n');
                }
                else if (ch == L'\t')
                {
                    value.push_back(L' ');
                }
                else if (ch == L'\n' || ch >= 32)
                {
                    value.push_back(ch);
                }
            }

            GlobalUnlock(handle);
        }
    }

    CloseClipboard();

    InsertNoteText(note, value);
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

            if (note->editing)
                return 0;

            if (g_activeEditor)
                EndInlineEdit(*g_activeEditor);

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

        case WM_KEYDOWN:
        {
            if (!note->editing)
                break;

            bool ctrl =
                (GetKeyState(VK_CONTROL) & 0x8000) != 0;

            bool alt =
                (GetKeyState(VK_MENU) & 0x8000) != 0;

            if (wParam == VK_ESCAPE)
            {
                EndInlineEdit(*note);
                return 0;
            }

            if (ctrl && !alt && wParam == 'A')
            {
                note->selectAll = true;
                RenderNote(*note);
                return 0;
            }

            if (ctrl && !alt && wParam == 'V')
            {
                PasteNoteText(*note);
                return 0;
            }

            if (wParam == VK_DELETE &&
                note->selectAll)
            {
                DeleteLastCharacter(*note);
                return 0;
            }

            return 0;
        }

        case WM_CHAR:
        {
            if (!note->editing)
                return 0;

            switch (wParam)
            {
                case 8:
                    DeleteLastCharacter(*note);
                    break;

                case 13:
                    InsertNoteText(*note, L"\n");
                    break;

                case 9:
                    InsertNoteText(*note, L"    ");
                    break;

                default:
                    if (wParam >= 32 && wParam != 127)
                    {
                        InsertNoteText(
                            *note,
                            std::wstring(
                                1,
                                static_cast<wchar_t>(wParam)
                            )
                        );
                    }
                    break;
            }

            return 0;
        }

        case WM_KILLFOCUS:
            if (note->editing)
                EndInlineEdit(*note);

            return 0;

        case WM_CONTEXTMENU:
            if (note->editing)
                EndInlineEdit(*note);

            ShowNoteMenu(*note);
            return 0;

        case WM_CLOSE:
            if (!g_editing)
                DeleteNote(note);

            return 0;

        case WM_WINDOWPOSCHANGED:
            SyncShadow(*note);
            break;

        case WM_NCDESTROY:
            if (g_activeEditor == note)
                g_activeEditor = nullptr;

            note->editing = false;
            note->selectAll = false;

            if (note->shadow)
            {
                HWND shadow = note->shadow;
                note->shadow = nullptr;
                note->shadowReady = false;

                DestroyWindow(shadow);
            }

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

    // New notes start with blank paper.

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

    note->shadow = CreateWindowExW(
        WS_EX_LAYERED |
        WS_EX_TOPMOST |
        WS_EX_TOOLWINDOW |
        WS_EX_TRANSPARENT |
        WS_EX_NOACTIVATE,

        L"STATIC",
        L"PaperMess Shadow",
        WS_POPUP,

        position.x - (PAPER_CANVAS - WIDTH) / 2,
        position.y - (PAPER_CANVAS - HEIGHT) / 2,
        PAPER_CANVAS,
        PAPER_CANVAS,

        nullptr,
        nullptr,
        g_instance,
        nullptr
    );

    if (!note->shadow)
    {
        DestroyWindow(note->hwnd);

        MessageBoxW(
            nullptr,
            L"Unable to create shadow window.",
            L"PaperMess",
            MB_OK | MB_ICONERROR
        );

        return;
    }

    if (!RenderNote(*note) || !note->shadowReady)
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

    if ((*it)->editing)
        EndInlineEdit(*(*it));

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
