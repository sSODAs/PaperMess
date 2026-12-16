#pragma once
#include <objidl.h>
#include <gdiplus.h>
#include <windowsx.h>

namespace ModernPanel {
using namespace Gdiplus;

constexpr int W = 392;
constexpr int H = 650;

constexpr DWORD White    = 0xFFFFFF;
constexpr DWORD Text     = 0x252525;
constexpr DWORD Muted    = 0x777777;
constexpr DWORD Border   = 0xDEDEDE;
constexpr DWORD Hover    = 0xF5F5F5;
constexpr DWORD Selected = 0xE9E9E9;
constexpr DWORD Danger   = 0xB94D4D;

constexpr DWORD Inks[] = {
    0x181814,
    0xB74444,
    0x345CB6,
    0x327457,
    0xFFFFFF
};

enum Action {
    Close = 1,
    Done,
    Reset,
    Remove,

    FontField = 10,
    FontSmaller,
    FontLarger,
    FamilyDrop,

    PaperBase = 100,
    InkBase = 110,
    HorizontalBase = 120,
    VerticalBase = 130,
    PresetBase = 140,
    FamilyBase = 160
};

struct Hit {
    RECT r;
    int id;
};

inline std::vector<Hit> hits;
inline ULONG_PTR token = 0;
inline int hover = 0, menu = 0;
inline bool editingSize = false, replaceInput = false;
inline std::wstring input;

inline Color C(DWORD rgb) {
    return Color(0xFF000000u | rgb);
}

inline COLORREF Ink(DWORD rgb) {
    return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
}

inline void Round(
    Graphics& g,
    float x, float y,
    float w, float h,
    float r,
    DWORD fill,
    DWORD line = 0)
{
    GraphicsPath p;
    float d = r * 2.0f;

    p.AddArc(x, y, d, d, 180.f, 90.f);
    p.AddArc(x + w - d, y, d, d, 270.f, 90.f);
    p.AddArc(x + w - d, y + h - d, d, d, 0.f, 90.f);
    p.AddArc(x, y + h - d, d, d, 90.f, 90.f);
    p.CloseFigure();

    SolidBrush b(C(fill));
    g.FillPath(&b, &p);

    if (line) {
        Pen pen(C(line), 1.f);
        g.DrawPath(&pen, &p);
    }
}

inline void Label(
    Graphics& g,
    const std::wstring& value,
    float x, float y,
    float w, float h,
    float size = 13,
    DWORD color = Text,
    bool center = false,
    bool bold = false)
{
    Font f(
        L"Segoe UI",
        size,
        bold ? FontStyleBold : FontStyleRegular,
        UnitPixel
    );

    SolidBrush b(C(color));
    StringFormat fmt;

    fmt.SetAlignment(center ? StringAlignmentCenter : StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    fmt.SetTrimming(StringTrimmingEllipsisCharacter);

    g.DrawString(
        value.c_str(),
        -1,
        &f,
        RectF(x, y, w, h),
        &fmt,
        &b
    );
}

inline void Add(int id, int x, int y, int w, int h) {
    hits.push_back({ {x, y, x + w, y + h}, id });
}

inline int HitAt(int x, int y) {
    POINT p{ x, y };

    for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
        if (PtInRect(&it->r, p))
            return it->id;
    }

    return 0;
}

inline void Line(Graphics& g, int y) {
    Pen p(C(0xEEEEEE), 1.f);
    g.DrawLine(&p, 24, y, W - 24, y);
}

inline void Button(
    Graphics& g,
    int id,
    const std::wstring& title,
    int x, int y, int w, int h,
    bool active = false,
    DWORD fg = Text,
    DWORD bg = White,
    float fs = 13)
{
    DWORD fill =
        active ? Selected :
        (hover == id ? (bg == Text ? 0x444444 : Hover) : bg);

    DWORD stroke =
        bg == Text ? Text :
        (active ? 0xAAAAAA : Border);

    if (id == FontField && editingSize)
        stroke = Text;

    Round(g, static_cast<float>(x), static_cast<float>(y),
          static_cast<float>(w), static_cast<float>(h),
          8.f, fill, stroke);

    Label(g, title, x + 3, y, w - 6, h, fs, fg, true, active);
    Add(id, x, y, w, h);
}

inline void Swatch(
    Graphics& g,
    int id,
    int x, int y,
    DWORD color,
    bool active)
{
    if (active || hover == id) {
        Pen ring(C(active ? Text : 0xAAAAAA), active ? 1.6f : 1.0f);
        g.DrawEllipse(&ring, x - 3, y - 3, 30, 30);
    }

    SolidBrush b(C(color));
    g.FillEllipse(&b, x, y, 24, 24);

    Pen edge(C(Border), 1.f);
    g.DrawEllipse(&edge, x, y, 24, 24);

    if (active) {
        Pen p(C(id >= InkBase && color != White ? White : Text), 1.6f);
        p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawLine(&p, x + 6, y + 12, x + 10, y + 16);
        g.DrawLine(&p, x + 10, y + 16, x + 18, y + 8);
    }

    Add(id, x - 3, y - 3, 30, 30);
}

inline void AlignIcon(
    Graphics& g,
    int id,
    int x, int y,
    int index,
    bool vertical,
    bool active)
{
    if (active || hover == id) {
        Round(g, x, y, 40, 36, 6,
            active ? 0xE9E9E9 : 0xF5F5F5);
    }

    Pen p(C(Text), 1.5f);
    p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);

    if (!vertical) {
        for (int k = 0; k < 4; ++k) {
            int len = index == 3 ? 20 : (k%2 ? 12 : 20);

            int left =
                index == 1 ? x+20-len/2 :
                index == 2 ? x+30-len :
                             x+10;

            g.DrawLine(&p,
                left, y+10+k*5,
                left+len, y+10+k*5);
        }
    }
    else {
        // Distinct top, middle and bottom reference lines.
        if (index == 0) {
            g.DrawLine(&p, x+9, y+8, x+31, y+8);
        }
        else if (index == 1) {
            g.DrawLine(&p, x+8, y+18, x+11, y+18);
            g.DrawLine(&p, x+29, y+18, x+32, y+18);
        }
        else {
            g.DrawLine(&p, x+9, y+28, x+31, y+28);
        }

        int startY =
            index == 0 ? y+13 :
            index == 1 ? y+14 :
                         y+15;

        for (int k = 0; k < 3; ++k) {
            g.DrawLine(&p,
                x+14, startY+k*4,
                x+26, startY+k*4);
        }
    }

    Add(id, x, y, 40, 36);
}

// Flat dropdown item: no individual button border.
inline void MenuRow(
    Graphics& g,
    int id,
    const std::wstring& text,
    int x, int y, int w, int h,
    bool active)
{
    if (hover == id || active) {
        Round(g, x, y, w, h, 5,
            hover == id ? 0xF0F0F0 : 0xF5F5F5);
    }

    Label(g, text,
        x+10, y, w-36, h,
        13, Text, false, false);

    if (active) {
        Pen p(C(Text), 1.4f);
        p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);

        g.DrawLine(&p,
            x+w-23, y+h/2,
            x+w-18, y+h/2+4);

        g.DrawLine(&p,
            x+w-18, y+h/2+4,
            x+w-11, y+h/2-4);
    }

    Add(id, x, y, w, h);
}

// Visual paper shape instead of a rectangular text button.
inline void PresetTile(
    Graphics& g,
    int id,
    const wchar_t* text,
    int x, int y,
    int shapeW, int shapeH,
    bool active)
{
    constexpr int w = 108;
    constexpr int h = 48;

    if (active || hover == id) {
        Round(g, x, y, w, h, 7,
            active ? 0xEEEEEE : 0xF7F7F7);
    }

    float px = x+(w-shapeW)*0.5f;
    float py = y+(30-shapeH)*0.5f;

    Round(g, px, py,
        shapeW, shapeH, 1.5f,
        active ? 0xDADADA : White,
        active ? 0x555555 : 0x888888);

    Label(g, text,
        x, y+30, w, 16,
        12, Text, true, false);

    Add(id, x, y, w, h);
}

inline int Preset(const Note& n) {
    for (int i = 0; i < static_cast<int>(std::size(PaperFormat::PRESETS)); ++i) {
        auto p = PaperFormat::PRESETS[i];
        if (n.width == p.width && n.height == p.height)
            return i;
    }
    return -1;
}

inline void Draw(Graphics& g, const Note& n) {
    hits.clear();

    g.Clear(C(White));
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

    Round(g, .5f, .5f, W-1.f, H-1.f, 20, White, Border);

    // Header

    Label(g, L"Note settings",
        24, 16, 280, 32, 21, Text, false, true);

    Button(g, Close, L"\u00D7",
        338, 18, 30, 30, false, Muted, White, 18);

    Label(g,
        RichText::HasSelection(n)
            ? L"Formatting selected text"
            : L"Formatting whole note",
        24, 50, 320, 22, 13, Muted);

    // Paper colors

    Label(g, L"Paper", 24, 87, 90, 26, 14, Text);

    for (int i = 0; i < COLOR_COUNT; ++i) {
        Swatch(g, PaperBase+i,
            134+i*50, 88,
            PALETTE[i].body & 0xFFFFFF,
            n.colorIndex == i);
    }

    Line(g, 132);

    // Typography

    Label(g, L"Font", 24, 151, 160, 24, 14, Text);

    auto family = RichText::Common(n, &NoteStyle::face);
    auto size = RichText::Common(n, &NoteStyle::size);

    std::wstring fname =
        family ? PaperFormat::FONTS[*family] : L"Mixed fonts";

    std::wstring fsize =
        size ? std::to_wstring(*size) : L"";

    Round(g, 24, 184, 190, 42, 10,
        hover == FamilyDrop ? Hover : White, Border);

    Label(g, fname, 36, 184, 148, 42, 14, Text);

    Label(g, L"\u2304",
        188, 184, 22, 42, 15, Muted, true);

    Add(FamilyDrop, 24, 184, 190, 42);

    Button(g, FontField,
        editingSize ? input + L"|" : fsize,
        224, 184, 56, 42, false, Text, White, 15);

    Button(g, FontSmaller, L"A\u2212",
        290, 184, 34, 42, false, Text, White, 13);

    Button(g, FontLarger, L"A+",
        334, 184, 34, 42, false, Text, White, 13);

    // Ink colors

    Label(g, L"Ink", 24, 250, 90, 26, 14, Text);

    auto ink = RichText::Common(n, &NoteStyle::ink);

    for (int i = 0; i < 5; ++i) {
        Swatch(g, InkBase+i,
            134+i*50, 251,
            Inks[i],
            ink && *ink == Ink(Inks[i]));
    }

    Line(g, 295);

    // Alignment groups

    Label(g, L"Alignment",
        24, 314, 200, 24, 14, Text);

    int a = RichText::CommonAlignment(n);

    for (int i = 0; i < 4; ++i) {
        AlignIcon(g, HorizontalBase+i,
            24+i*43, 352,
            i, false, a == i);
    }

    {
        Pen p(C(0xE2E2E2), 1.f);
        g.DrawLine(&p, 216, 356, 216, 384);
    }

    for (int i = 0; i < 3; ++i) {
        AlignIcon(g, VerticalBase+i,
            238+i*45, 352,
            i, true, n.verticalAlign == i);
    }

    Line(g, 412);

    // Paper presets

    Label(g, L"Paper preset",
        24, 431, 200, 24, 14, Text);

    const wchar_t* names[] = {
        L"Small", L"Standard", L"Large",
        L"Landscape", L"Portrait", L"Wide strip"
    };

    const int shapeW[] = {14, 20, 26, 32, 16, 38};
    const int shapeH[] = {14, 20, 26, 18, 28, 11};

    int preset = Preset(n);

    for (int i = 0; i < 6; ++i) {
        PresetTile(g, PresetBase+i,
            names[i],
            24+(i%3)*118,
            459+(i/3)*51,
            shapeW[i], shapeH[i],
            preset == i);
    }

    Line(g, 576);

    // Footer

    constexpr int footerY = 592;

    // Delete icon

    Round(g, 24, footerY, 36, 36, 8,
        hover == Remove ? 0xFCEEEE : White);

    {
        Pen p(C(Danger), 1.5f);

        g.DrawLine(&p, 34, footerY+12,
                       50, footerY+12);

        g.DrawRectangle(&p,
            36, footerY+12, 12, 14);

        g.DrawLine(&p, 39, footerY+9,
                       45, footerY+9);

        g.DrawLine(&p, 40, footerY+15,
                       40, footerY+23);

        g.DrawLine(&p, 44, footerY+15,
                       44, footerY+23);
    }

    Add(Remove, 24, footerY, 36, 36);

    // Single Reset action

    Round(g, 210, footerY, 70, 36, 6,
        hover == Reset ? Hover : White);

    Label(g, L"Reset",
        210, footerY, 70, 36,
        13, Muted, true);

    Add(Reset, 210, footerY, 70, 36);

    Button(g, Done, L"Done",
        288, footerY, 80, 36,
        false, White, Text, 14);

    // Font family popup

    if (menu == FamilyDrop) {
        Round(g, 24, 232, 190, 198, 9,
            White, 0xD8D8D8);

        Add(0, 24, 232, 190, 198);

        for (int i = 0;
             i < static_cast<int>(
                 std::size(PaperFormat::FONTS));
             ++i)
        {
            MenuRow(g, FamilyBase+i,
                PaperFormat::FONTS[i],
                30, 238+i*31,
                178, 29,
                family && *family == i);
        }
    }
}

inline void Cancel() {
    editingSize = false;
    replaceInput = false;
    input.clear();
    menu = 0;
}

inline void Commit(Note& n) {
    if (!editingSize)
        return;

    auto value = input;

    editingSize = false;
    replaceInput = false;
    input.clear();

    if (value.empty())
        return;

    try {
        RichText::Apply(n, &NoteStyle::size, std::clamp(std::stoi(value), 12, 48));
        RenderAndSync(n);
    }
    catch (...) {
    }
}
}

inline void UpdateFormatPanelFromNote(const Note&) {
    if (g_formatPanel)
        InvalidateRect(g_formatPanel, nullptr, FALSE);
}

inline void HideFormatPanel() {
    Note* old = g_formatTarget;
    g_formatTarget = nullptr;
    ModernPanel::Cancel();
    ModernPanel::hover = 0;

    if (g_formatPanel)
        ShowWindow(g_formatPanel, SW_HIDE);

    if (IsLiveNote(old)) {
        RichText::Collapse(*old);
        RenderAndSync(*old);
    }
}

inline bool EnsureFormatPanel();

inline void ShowFormatPanel(Note& n) {
    if (!EnsureFormatPanel())
        return;

    if (g_formatTarget && g_formatTarget != &n)
        HideFormatPanel();

    g_formatTarget = &n;

    if (g_activeEditor)
        EndInlineEdit(*g_activeEditor);

    ModernPanel::Cancel();
    BringNoteToFront(n);
    RenderAndSync(n);

    POINT cursor{};
    GetCursorPos(&cursor);

    MONITORINFO info{};
    info.cbSize = sizeof(info);
    RECT work{};

    if (GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &info))
        work = info.rcWork;
    else
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

    int x = cursor.x + 10;
    int y = cursor.y + 10;

    if (x + ModernPanel::W > work.right)
        x = cursor.x - ModernPanel::W - 10;

    x = std::clamp(
        x,
        static_cast<int>(work.left),
        std::max(static_cast<int>(work.left), static_cast<int>(work.right) - ModernPanel::W)
    );

    y = std::clamp(
        y,
        static_cast<int>(work.top),
        std::max(static_cast<int>(work.top), static_cast<int>(work.bottom) - ModernPanel::H)
    );

    SetWindowPos(
        g_formatPanel,
        HWND_TOPMOST,
        x, y,
        ModernPanel::W,
        ModernPanel::H,
        SWP_SHOWWINDOW
    );

    SetForegroundWindow(g_formatPanel);
    SetFocus(g_formatPanel);
    UpdateFormatPanelFromNote(n);
}

inline void HandlePanelAction(Note& n, int id) {
    using namespace ModernPanel;

    if (!id)
        return;

    if (id == Close || id == Done) {
        if (id == Done && editingSize)
            Commit(n);

        HideFormatPanel();
        return;
    }

    if (editingSize && id != FontField)
        Commit(n);

    if (id == Remove) {
        HideFormatPanel();
        DeleteNote(&n);
        return;
    }

    if (id == FontField) {
        editingSize = true;
        replaceInput = true;
        input = RichText::Common(n, &NoteStyle::size)
            ? std::to_wstring(*RichText::Common(n, &NoteStyle::size))
            : L"";
        return;
    }

    if (id >= PaperBase && id < PaperBase + COLOR_COUNT) {
        n.colorIndex = id - PaperBase;
    }
    else if (id >= InkBase && id < InkBase + 5) {
        RichText::Apply(n, &NoteStyle::ink, Ink(Inks[id - InkBase]));
    }
    else if (id >= FamilyBase && id < FamilyBase + static_cast<int>(std::size(PaperFormat::FONTS))) {
        RichText::Apply(n, &NoteStyle::face, id - FamilyBase);
        menu = 0;
    }
    else if (id >= HorizontalBase && id < HorizontalBase + 4) {
        RichText::SetAlignment(n, id - HorizontalBase);
    }
    else if (id >= VerticalBase && id < VerticalBase + 3) {
        n.verticalAlign = id - VerticalBase;
    }
    else if (id >= PresetBase && id < PresetBase + 6) {
        const auto& preset = PaperFormat::PRESETS[id - PresetBase];
        SetNoteSize(n, preset.width, preset.height);
        RenderAndSync(n);
        return;
    }
    else if (id == FamilyDrop) {
        menu = (menu == FamilyDrop) ? 0 : FamilyDrop;
        UpdateFormatPanelFromNote(n);
        return;
    }
    else if (id == FontSmaller) {
        auto current = RichText::Common(n, &NoteStyle::size);
        int value = current ? *current : n.fontSize;
        RichText::Apply(n, &NoteStyle::size, std::clamp(value - 1, 12, 48));
    }
    else if (id == FontLarger) {
        auto current = RichText::Common(n, &NoteStyle::size);
        int value = current ? *current : n.fontSize;
        RichText::Apply(n, &NoteStyle::size, std::clamp(value + 1, 12, 48));
    }
    else if (id == Reset) {
        n.angle = 0.0;

        ResetNoteFormatting(n);

        // Reset rich-text formatting across the note.
        n.richStyles.assign(
            n.text.size(),
            RichText::Default(n)
        );

        n.paragraphStyles.assign(
            n.text.size()+1,
            n.horizontalAlign
        );

        RenderAndSync(n);
        return;
    }

    RenderAndSync(n);
}

inline LRESULT CALLBACK FormatPanelProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    using namespace ModernPanel;

    switch (message) {
    case WM_CREATE:
    {
        GdiplusStartupInput startup;

        if (GdiplusStartup(&token, &startup, nullptr) != Ok)
            return -1;

        ApplyModernCorner(hwnd);

        HRGN region = CreateRoundRectRgn(0, 0, W + 1, H + 1, 40, 40);

        if (region) {
            if (!SetWindowRgn(hwnd, region, TRUE))
                DeleteObject(region);
        }

        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);

        {
            Bitmap frame(W, H, PixelFormat32bppPARGB);
            Graphics buffer(&frame);

            if (IsLiveNote(g_formatTarget))
                Draw(buffer, *g_formatTarget);
            else
                buffer.Clear(C(White));

            buffer.Flush(FlushIntentionSync);

            Graphics screen(dc);
            screen.DrawImage(&frame, 0, 0, W, H);
        }

        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE:
    {
        int next = HitAt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));

        if (next != hover) {
            hover = next;
            InvalidateRect(hwnd, nullptr, FALSE);
        }

        TRACKMOUSEEVENT track{};
        track.cbSize = sizeof(track);
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = hwnd;
        TrackMouseEvent(&track);

        return 0;
    }

    case WM_MOUSELEAVE:
        hover = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_SETCURSOR:
        SetCursor(
            LoadCursorW(
                nullptr,
                hover == FontField ? IDC_IBEAM :
                hover ? IDC_HAND : IDC_ARROW
            )
        );
        return TRUE;

    case WM_LBUTTONDOWN:
    {
        if (!IsLiveNote(g_formatTarget))
            return 0;

        SetFocus(hwnd);

        int id = HitAt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        HandlePanelAction(*g_formatTarget, id);

        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_KEYDOWN:
    {
        if (wParam == VK_ESCAPE) {
            if (editingSize)
                Cancel();
            else
                HideFormatPanel();
        }
        else if (wParam == VK_RETURN && editingSize && IsLiveNote(g_formatTarget)) {
            Commit(*g_formatTarget);
        }
        else if (editingSize && wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            replaceInput = true;
        }

        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_CHAR:
    {
        if (!editingSize)
            return 0;

        wchar_t ch = static_cast<wchar_t>(wParam);

        if (ch == L'\b') {
            if (replaceInput)
                input.clear();
            else if (!input.empty())
                input.pop_back();

            replaceInput = false;
        }
        else if (ch >= L'0' && ch <= L'9') {
            if (replaceInput) {
                input.clear();
                replaceInput = false;
            }

            if (input.size() < 2)
                input.push_back(ch);
        }

        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && g_formatTarget)
            HideFormatPanel();
        return 0;

    case WM_CLOSE:
        HideFormatPanel();
        return 0;

    case WM_DESTROY:
        if (token) {
            GdiplusShutdown(token);
            token = 0;
        }

        g_formatPanel = nullptr;
        return 0;
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

inline bool EnsureFormatPanel() {
    if (g_formatPanel)
        return true;

    g_formatPanel = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        FORMAT_PANEL_CLASS,
        L"PaperMess",
        WS_POPUP,
        0, 0,
        ModernPanel::W,
        ModernPanel::H,
        nullptr,
        nullptr,
        g_instance,
        nullptr
    );

    return g_formatPanel != nullptr;
}
