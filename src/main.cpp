#include <windows.h>
#include <cstdint>

constexpr int WIDTH  = 280;
constexpr int HEIGHT = 250;
constexpr int MARGIN = 12;

constexpr int HOTKEY_HIDE = 1;
constexpr int HOTKEY_PASS = 2;
constexpr int HOTKEY_EXIT = 3;

bool g_dragging = false;
bool g_clickThrough = false;

POINT g_dragOffset{};

// --------------------------------------------------
// Rendering
// --------------------------------------------------

bool RenderNote(HWND hwnd)
{
    HDC screenDC = GetDC(nullptr);
    HDC memoryDC = CreateCompatibleDC(screenDC);

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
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

    if (!screenDC || !memoryDC || !bitmap || !bits)
    {
        if (bitmap) DeleteObject(bitmap);
        if (memoryDC) DeleteDC(memoryDC);
        if (screenDC) ReleaseDC(nullptr, screenDC);
        return false;
    }

    HGDIOBJ oldBitmap = SelectObject(memoryDC, bitmap);
    auto* pixels = static_cast<uint32_t*>(bits);

    // Draw paper with a fully transparent outer margin.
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
                color = 0xFFFFE99D;

                if (y < MARGIN + 30)
                    color = 0xFFF3DB86;
            }

            pixels[y * WIDTH + x] = color;
        }
    }

    // Draw temporary note content.
    HFONT font = CreateFontW(
        -23, 0, 0, 0,
        FW_NORMAL,
        FALSE, FALSE, FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,
        DEFAULT_PITCH,
        L"Segoe UI"
    );

    HGDIOBJ oldFont = SelectObject(memoryDC, font);

    SetBkMode(memoryDC, TRANSPARENT);
    SetTextColor(memoryDC, RGB(70, 60, 40));

    RECT textRect{
        MARGIN + 18,
        MARGIN + 48,
        WIDTH - MARGIN - 18,
        HEIGHT - MARGIN - 12
    };

    DrawTextW(
        memoryDC,
        L"PaperMess\n\n"
        L"Drag me around.\n"
        L"Stick me anywhere.",
        -1,
        &textRect,
        DT_LEFT | DT_TOP |
        DT_WORDBREAK | DT_NOPREFIX
    );

    GdiFlush();

    // Restore opaque alpha after GDI text rendering.
    for (int y = MARGIN; y < HEIGHT - MARGIN; ++y)
    {
        for (int x = MARGIN; x < WIDTH - MARGIN; ++x)
        {
            pixels[y * WIDTH + x] |= 0xFF000000;
        }
    }

    SIZE size{ WIDTH, HEIGHT };
    POINT source{ 0, 0 };

    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    BOOL result = UpdateLayeredWindow(
        hwnd,
        screenDC,
        nullptr,
        &size,
        memoryDC,
        &source,
        0,
        &blend,
        ULW_ALPHA
    );

    SelectObject(memoryDC, oldFont);
    SelectObject(memoryDC, oldBitmap);

    if (font) DeleteObject(font);
    DeleteObject(bitmap);
    DeleteDC(memoryDC);
    ReleaseDC(nullptr, screenDC);

    return result != FALSE;
}

// --------------------------------------------------
// Overlay interaction
// --------------------------------------------------

void ToggleClickThrough(HWND hwnd)
{
    g_clickThrough = !g_clickThrough;

    LONG_PTR style = GetWindowLongPtrW(
        hwnd,
        GWL_EXSTYLE
    );

    if (g_clickThrough)
        style |= WS_EX_TRANSPARENT;
    else
        style &= ~WS_EX_TRANSPARENT;

    SetWindowLongPtrW(
        hwnd,
        GWL_EXSTYLE,
        style
    );

    SetWindowPos(
        hwnd,
        HWND_TOPMOST,
        0, 0, 0, 0,
        SWP_NOMOVE |
        SWP_NOSIZE |
        SWP_NOACTIVATE |
        SWP_FRAMECHANGED
    );
}

// --------------------------------------------------
// Window procedure
// --------------------------------------------------

LRESULT CALLBACK WindowProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
        case WM_LBUTTONDOWN:
        {
            POINT cursor{};
            RECT window{};

            GetCursorPos(&cursor);
            GetWindowRect(hwnd, &window);

            g_dragOffset.x = cursor.x - window.left;
            g_dragOffset.y = cursor.y - window.top;

            g_dragging = true;
            SetCapture(hwnd);

            return 0;
        }

        case WM_MOUSEMOVE:
        {
            if (g_dragging)
            {
                POINT cursor{};
                GetCursorPos(&cursor);

                SetWindowPos(
                    hwnd,
                    HWND_TOPMOST,
                    cursor.x - g_dragOffset.x,
                    cursor.y - g_dragOffset.y,
                    0, 0,
                    SWP_NOSIZE | SWP_NOACTIVATE
                );
            }

            return 0;
        }

        case WM_LBUTTONUP:
        {
            g_dragging = false;

            if (GetCapture() == hwnd)
                ReleaseCapture();

            return 0;
        }

        case WM_CAPTURECHANGED:
        {
            g_dragging = false;
            return 0;
        }

        case WM_HOTKEY:
        {
            switch (wParam)
            {
                case HOTKEY_HIDE:
                    ShowWindow(
                        hwnd,
                        IsWindowVisible(hwnd)
                            ? SW_HIDE
                            : SW_SHOWNOACTIVATE
                    );
                    break;

                case HOTKEY_PASS:
                    ToggleClickThrough(hwnd);
                    break;

                case HOTKEY_EXIT:
                    DestroyWindow(hwnd);
                    break;
            }

            return 0;
        }

        case WM_DESTROY:
        {
            UnregisterHotKey(hwnd, HOTKEY_HIDE);
            UnregisterHotKey(hwnd, HOTKEY_PASS);
            UnregisterHotKey(hwnd, HOTKEY_EXIT);

            PostQuitMessage(0);
            return 0;
        }
    }

    return DefWindowProcW(
        hwnd,
        message,
        wParam,
        lParam
    );
}

// --------------------------------------------------
// Application entry point
// --------------------------------------------------

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE,
    PWSTR,
    int)
{
    SetProcessDPIAware();

    const wchar_t CLASS_NAME[] =
        L"PaperMessOverlay";

    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = CLASS_NAME;
    windowClass.hCursor = LoadCursorW(
        nullptr,
        IDC_ARROW
    );

    if (!RegisterClassW(&windowClass))
        return 1;

    HWND hwnd = CreateWindowExW(
        WS_EX_LAYERED |
        WS_EX_TOPMOST |
        WS_EX_TOOLWINDOW,

        CLASS_NAME,
        L"PaperMess",
        WS_POPUP,

        300, 200,
        WIDTH, HEIGHT,

        nullptr,
        nullptr,
        instance,
        nullptr
    );

    if (!hwnd)
        return 1;

    bool hideRegistered = RegisterHotKey(
        hwnd, HOTKEY_HIDE,
        MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
        'H'
    );

    bool passRegistered = RegisterHotKey(
        hwnd, HOTKEY_PASS,
        MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
        'P'
    );

    bool exitRegistered = RegisterHotKey(
        hwnd, HOTKEY_EXIT,
        MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
        'Q'
    );

    if (!hideRegistered ||
        !passRegistered ||
        !exitRegistered)
    {
        MessageBoxW(
            nullptr,
            L"Unable to register global hotkeys.",
            L"PaperMess",
            MB_OK | MB_ICONERROR
        );

        DestroyWindow(hwnd);
        return 1;
    }

    if (!RenderNote(hwnd))
    {
        MessageBoxW(
            nullptr,
            L"Unable to render overlay.",
            L"PaperMess",
            MB_OK | MB_ICONERROR
        );

        DestroyWindow(hwnd);
        return 1;
    }

    ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    MSG message{};

    while (GetMessageW(
        &message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    return 0;
}
