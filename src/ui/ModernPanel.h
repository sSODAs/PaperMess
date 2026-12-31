#pragma once
#include "app/AppContext.h"
#include "text/RichText.h"
#include "ui/AcrylicSurface.h"
#include "ui/AcrylicMenu.h"
#include "image/ImageNoteActions.h"
#include <objidl.h>
#include <gdiplus.h>
#include <windowsx.h>

namespace ModernPanel
{
    using namespace Gdiplus;

    inline constexpr int W = 392;
    inline constexpr int H = 740;
    inline constexpr int CornerRadius = 16;

    inline void ApplyPanelRegion(HWND hwnd)
    {
        HRGN region = CreateRoundRectRgn(
            0, 0,
            W + 1, H + 1,
            CornerRadius * 2,
            CornerRadius * 2);

        if (region)
        {
            if (!SetWindowRgn(hwnd, region, TRUE))
                DeleteObject(region);
        }
    }

    inline constexpr DWORD White = 0xFFFFFF;
    inline constexpr DWORD Text = 0x252525;
    inline constexpr DWORD Muted = 0x777777;
    inline constexpr DWORD Border = 0xDEDEDE;
    inline constexpr DWORD Hover = 0xF5F5F5;
    inline constexpr DWORD Selected = 0xE9E9E9;
    inline constexpr DWORD Danger = 0xB94D4D;

    inline constexpr DWORD Highlights[] = {0xA9DDB5, 0xFFB4C8, 0xCBB8EF, 0xFFE66D, 0xA8D5F7};

    inline constexpr DWORD Inks[] = {
        0x181814,
        0xB74444,
        0x345CB6,
        0x327457,
        0xFFFFFF};

    enum Action
    {
        Close = 1,
        Done,
        Remove = 4,
        AddImage,

        FontField = 10,
        FontSmaller,
        FontLarger,
        FamilyDrop,
        WeightBase = 20,
        DecorUnderline = 24,
        DecorStrike = 25,
        TaskChecklist = 26,
        TaskColorBase = 30,

        HighlightBase = 90,
        PaperBase = 100,
        InkBase = 110,
        HorizontalBase = 120,
        VerticalBase = 130,
        PresetBase = 140,
        FamilyBase = 160
    };

    struct Hit
    {
        RECT r;
        int id;
    };

    inline std::vector<Hit> hits;
    inline ULONG_PTR token = 0;
    inline int hover = 0, menu = 0;
    inline bool editingSize = false, replaceInput = false;
    inline std::wstring input;
    inline bool glassStyle = false;
    struct GlassStyleScope
    {
        bool old;
        explicit GlassStyleScope(bool enabled) : old(glassStyle) { glassStyle = enabled; }
        ~GlassStyleScope() { glassStyle = old; }
    };

    inline Color C(DWORD rgb)
    {
        return Color(0xFF000000u | rgb);
    }

    inline COLORREF Ink(DWORD rgb)
    {
        return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
    }

    inline void Round(
        Graphics &g,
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

        if (fill != AcrylicSurface::NoFill)
        {
            Color color = glassStyle && fill == White ? Color(145, 255, 255, 255) : C(fill);
            SolidBrush b(color);
            g.FillPath(&b, &p);
        }

        if (line)
        {
            Pen pen(C(line), 1.f);
            g.DrawPath(&pen, &p);
        }
    }

    inline void Label(
        Graphics &g,
        const std::wstring &value,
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
            UnitPixel);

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
            &b);
    }

    inline void Add(int id, int x, int y, int w, int h)
    {
        hits.push_back({{x, y, x + w, y + h}, id});
    }

    inline int HitAt(int x, int y)
    {
        POINT p{x, y};

        for (auto it = hits.rbegin(); it != hits.rend(); ++it)
        {
            if (PtInRect(&it->r, p))
                return it->id;
        }

        return 0;
    }

    inline void Line(Graphics &g, int y)
    {
        Pen p(C(0xEEEEEE), 1.f);
        g.DrawLine(&p, 24, y, W - 24, y);
    }

    inline void Button(
        Graphics &g,
        int id,
        const std::wstring &title,
        int x, int y, int w, int h,
        bool active = false,
        DWORD fg = Text,
        DWORD bg = White,
        float fs = 13)
    {
        DWORD fill =
            active ? Selected : (hover == id ? (bg == Text ? 0x444444 : Hover) : bg);

        DWORD stroke =
            bg == Text ? Text : (active ? 0xAAAAAA : Border);

        if (id == FontField && editingSize)
            stroke = Text;

        Round(g, static_cast<float>(x), static_cast<float>(y),
              static_cast<float>(w), static_cast<float>(h),
              8.f, fill, stroke);

        Label(g, title, x + 3, y, w - 6, h, fs, fg, true, active);
        Add(id, x, y, w, h);
    }

    // Match the other typography controls: equal size, clear active state,
    // and a real decoration glyph rather than a compressed text-only pill.
    inline void DecorationButton(Graphics &g, int id, int x, int y, bool active)
    {
        constexpr int width = 128, height = 32;
        const bool underline = id == DecorUnderline;
        Round(g, float(x), float(y), width, height, 8.f,
              active ? Selected : hover == id ? Hover
                                              : White,
              active ? 0xAAAAAA : Border);
        Font icon(L"Segoe UI", 16.f,
                  underline ? FontStyleUnderline : FontStyleStrikeout, UnitPixel);
        SolidBrush brush(C(Text));
        StringFormat fmt;
        fmt.SetAlignment(StringAlignmentCenter);
        fmt.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(underline ? L"U" : L"S", -1, &icon,
                     RectF(float(x + 7), float(y), 22.f, float(height)), &fmt, &brush);
        Label(g, underline ? L"Underline" : L"Strikethrough",
              x + 31, y, width - 36, height, 12, Text, false, active);
        Add(id, x, y, width, height);
    }

    inline void Swatch(
        Graphics &g,
        int id,
        int x, int y,
        DWORD color,
        bool active)
    {
        if (active || hover == id)
        {
            Pen ring(C(active ? Text : 0xAAAAAA), active ? 1.6f : 1.0f);
            g.DrawEllipse(&ring, x - 3, y - 3, 30, 30);
        }

        SolidBrush b(C(color));
        g.FillEllipse(&b, x, y, 24, 24);

        Pen edge(C(Border), 1.f);
        g.DrawEllipse(&edge, x, y, 24, 24);

        if (active)
        {
            Pen p(C(id >= InkBase && color != White ? White : Text), 1.6f);
            p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            g.DrawLine(&p, x + 6, y + 12, x + 10, y + 16);
            g.DrawLine(&p, x + 10, y + 16, x + 18, y + 8);
        }

        Add(id, x - 3, y - 3, 30, 30);
    }

    inline void AlignIcon(
        Graphics &g,
        int id,
        int x, int y,
        int index,
        bool vertical,
        bool active)
    {
        if (active || hover == id)
        {
            Round(g, x, y, 40, 36, 6,
                  active ? 0xE9E9E9 : 0xF5F5F5);
        }

        Pen p(C(Text), 1.5f);
        p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);

        if (!vertical)
        {
            for (int k = 0; k < 4; ++k)
            {
                int len = index == 3 ? 20 : (k % 2 ? 12 : 20);

                int left =
                    index == 1 ? x + 20 - len / 2 : index == 2 ? x + 30 - len
                                                               : x + 10;

                g.DrawLine(&p,
                           left, y + 10 + k * 5,
                           left + len, y + 10 + k * 5);
            }
        }
        else
        {
            // Distinct top, middle and bottom reference lines.
            if (index == 0)
            {
                g.DrawLine(&p, x + 9, y + 8, x + 31, y + 8);
            }
            else if (index == 1)
            {
                g.DrawLine(&p, x + 8, y + 18, x + 11, y + 18);
                g.DrawLine(&p, x + 29, y + 18, x + 32, y + 18);
            }
            else
            {
                g.DrawLine(&p, x + 9, y + 28, x + 31, y + 28);
            }

            int startY =
                index == 0 ? y + 13 : index == 1 ? y + 14
                                                 : y + 15;

            for (int k = 0; k < 3; ++k)
            {
                g.DrawLine(&p,
                           x + 14, startY + k * 4,
                           x + 26, startY + k * 4);
            }
        }

        Add(id, x, y, 40, 36);
    }

    // Flat dropdown item: no individual button border.
    inline void MenuRow(
        Graphics &g,
        int id,
        const std::wstring &text,
        int x, int y, int w, int h,
        bool active)
    {
        if (hover == id || active)
        {
            Round(g, x, y, w, h, 5,
                  hover == id ? 0xF0F0F0 : 0xF5F5F5);
        }

        Label(g, text,
              x + 10, y, w - 36, h,
              13, Text, false, false);

        if (active)
        {
            Pen p(C(Text), 1.4f);
            p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);

            g.DrawLine(&p,
                       x + w - 23, y + h / 2,
                       x + w - 18, y + h / 2 + 4);

            g.DrawLine(&p,
                       x + w - 18, y + h / 2 + 4,
                       x + w - 11, y + h / 2 - 4);
        }

        Add(id, x, y, w, h);
    }

    // Visual paper shape instead of a rectangular text button.
    inline void PresetTile(
        Graphics &g,
        int id,
        const wchar_t *text,
        int x, int y,
        int shapeW, int shapeH,
        bool active)
    {
        constexpr int w = 108;
        constexpr int h = 48;

        if (active || hover == id)
        {
            Round(g, x, y, w, h, 7,
                  active ? 0xEEEEEE : 0xF7F7F7);
        }

        float px = x + (w - shapeW) * 0.5f;
        float py = y + (30 - shapeH) * 0.5f;

        Round(g, px, py,
              shapeW, shapeH, 1.5f,
              active ? 0xDADADA : White,
              active ? 0x555555 : 0x888888);

        Label(g, text,
              x, y + 30, w, 16,
              12, Text, true, false);

        Add(id, x, y, w, h);
    }

    inline int Preset(const Note &n)
    {
        for (int i = 0; i < static_cast<int>(std::size(PaperFormat::PRESETS)); ++i)
        {
            auto p = PaperFormat::PRESETS[i];
            if (n.width == p.width && n.height == p.height)
                return i;
        }
        return -1;
    }

    inline void Draw(Graphics &g, const Note &n, bool glass = false)
    {
        GlassStyleScope style(glass);
        hits.clear();
        g.Clear(Color(0, 0, 0, 0));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

        Round(g, .5f, .5f, W - 1.f, H - 1.f, static_cast<float>(CornerRadius), glass ? AcrylicSurface::NoFill : White, Border);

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

        for (int i = 0; i < COLOR_COUNT; ++i)
        {
            Swatch(g, PaperBase + i,
                   134 + i * 50, 88,
                   PALETTE[i].body & 0xFFFFFF,
                   n.colorIndex == i);
        }

        Line(g, 132);

        // Typography

        Label(g, L"Font", 24, 151, 76, 24, 14, Text);
        const auto weight = RichText::Common(n, &NoteStyle::weight);
        constexpr int weights[] = {300, 400, 600, 700};
        const wchar_t *weightNames[] = {L"Light", L"Regular", L"Semi", L"Bold"};
        for (int i = 0; i < 4; ++i)
            Button(g, WeightBase + i, weightNames[i], 108 + i * 66, 148, 62, 30, weight && *weight == weights[i], Text, White, 12);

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

        const auto decoration = RichText::Common(n, &NoteStyle::decoration);
        Label(g, L"Style", 24, 238, 76, 32, 14, Text);
        DecorationButton(g, DecorUnderline, 108, 238, decoration && *decoration == 1);
        DecorationButton(g, DecorStrike, 240, 238, decoration && *decoration == 2);
        // Ink colors

        Label(g, L"Ink", 24, 282, 90, 26, 14, Text);

        auto ink = RichText::Common(n, &NoteStyle::ink);

        for (int i = 0; i < 5; ++i)
        {
            Swatch(g, InkBase + i,
                   134 + i * 50, 283,
                   Inks[i],
                   ink && *ink == Ink(Inks[i]));
        }

        Line(g, 322);

        // Marker colors apply to the selected range, or to the next typed text.
        Label(g, L"Highlight", 24, 329, 104, 28, 14, Text);
        const auto mark = RichText::HasSelection(n)
            ? RichText::Common(n, &NoteStyle::highlight)
            : std::optional<uint32_t>(RichText::CaretStyle(n).highlight);
        constexpr int order[] = {4, 2, 1, 5, 3, 0};
        for (int i = 0; i < 6; ++i)
        {
            const int color = order[i], id = HighlightBase + color;
            const int x = 134 + i * 39, y = 331;
            const bool active = mark && *mark == uint32_t(color);
            Round(g, x, y, 29, 25, 6,
                  color ? Highlights[color - 1] : White,
                  active ? Text : hover == id ? 0x888888 : Border);
            if (!color)
            {
                Pen slash(C(Muted), 1.5f);
                slash.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                g.DrawLine(&slash, x + 7, y + 19, x + 22, y + 6);
            }
            Add(id, x - 3, y - 3, 35, 31);
        }
        Line(g, 371);

        // Alignment groups

        Label(g, L"Task box",
              24, 386, 90, 24, 14, Text);

        int a = RichText::CommonAlignment(n);

        for (int i = 0; i < 4; ++i)
        {
            AlignIcon(g, HorizontalBase + i,
                      24 + i * 43, 434,
                      i, false, a == i);
        }

        {
            Pen p(C(0xE2E2E2), 1.f);
            g.DrawLine(&p, 216, 438, 216, 466);
        }

        for (int i = 0; i < 3; ++i)
        {
            AlignIcon(g, VerticalBase + i,
                      238 + i * 45, 434,
                      i, true, n.verticalAlign == i);
        }

        // Checklist tool in the formatting toolbar.
        const int tx = 116, ty = 384;
        Round(g, tx, ty, 40, 28, 6,
              hover == TaskChecklist ? Hover : White, Border);
        {
            Pen pen(C(Text), 1.4f);
            g.DrawRectangle(&pen, tx + 7, ty + 7, 13, 13);
            g.DrawLine(&pen, tx + 10, ty + 13, tx + 13, ty + 16);
            g.DrawLine(&pen, tx + 13, ty + 16, tx + 18, ty + 10);
            g.DrawLine(&pen, tx + 24, ty + 10, tx + 33, ty + 10);
            g.DrawLine(&pen, tx + 24, ty + 17, tx + 33, ty + 17);
        }
        Add(TaskChecklist, tx, ty, 40, 28);
        constexpr UINT32 taskColors[] = {0xD45B26,0x42966B,0xD45D83,0x8464BD,0xC69A20,0x438BC4};
        for (int i=0;i<6;++i)
        {
            const int cx=166+i*32, cy=388;
            Round(g,cx,cy,23,20,4,taskColors[i],hover==TaskColorBase+i?Text:Border);
            Add(TaskColorBase+i,cx,cy,23,20);
        }


        Line(g, 482);

        // Paper presets

        Label(g, L"Paper preset",
              24, 501, 200, 24, 14, Text);

        const wchar_t *names[] = {
            L"Small", L"Standard", L"Large",
            L"Landscape", L"Portrait", L"Wide strip"};

        const int shapeW[] = {14, 20, 26, 32, 16, 38};
        const int shapeH[] = {14, 20, 26, 18, 28, 11};

        int preset = Preset(n);

        for (int i = 0; i < 6; ++i)
        {
            PresetTile(g, PresetBase + i,
                       names[i],
                       24 + (i % 3) * 118,
                       529 + (i / 3) * 51,
                       shapeW[i], shapeH[i],
                       preset == i);
        }

        Line(g, 646);

        // Footer

        constexpr int footerY = 662;

        // Delete icon

        Round(g, 24, footerY, 36, 36, 8,
              hover == Remove ? 0xFCEEEE : White);

        {
            Pen p(C(Danger), 1.5f);

            g.DrawLine(&p, 34, footerY + 12,
                       50, footerY + 12);

            g.DrawRectangle(&p,
                            36, footerY + 12, 12, 14);

            g.DrawLine(&p, 39, footerY + 9,
                       45, footerY + 9);

            g.DrawLine(&p, 40, footerY + 15,
                       40, footerY + 23);

            g.DrawLine(&p, 44, footerY + 15,
                       44, footerY + 23);
        }

        Add(Remove, 24, footerY, 36, 36);

        // Image attachment icon, matching the delete button footprint.
        const bool canAddImage = n.imageFile.empty();
        Round(g, 70, footerY, 36, 36, 8,
              canAddImage && hover == AddImage ? Hover : White);
        {
            Pen p(C(canAddImage ? Text : Muted), 1.5f);
            p.SetLineJoin(LineJoinRound);
            const int x = 78, y = footerY + 9;
            g.DrawRectangle(&p, x, y, 20, 18);
            g.DrawEllipse(&p, x + 4, y + 3, 4, 4);
            Point mountains[] = {{x + 2, y + 15}, {x + 8, y + 9},
                                 {x + 12, y + 13}, {x + 16, y + 8},
                                 {x + 19, y + 11}};
            g.DrawLines(&p, mountains, 5);
        }
        if (canAddImage)
            Add(AddImage, 70, footerY, 36, 36);

        // Font family selection now uses the shared acrylic popup.
    }

    inline void Cancel()
    {
        editingSize = false;
        replaceInput = false;
        input.clear();
        menu = 0;
    }

    inline void Commit(Note &n)
    {
        if (!editingSize)
            return;

        auto value = input;

        editingSize = false;
        replaceInput = false;
        input.clear();

        if (value.empty())
            return;

        try
        {
            RichText::Apply(n, &NoteStyle::size, std::clamp(std::stoi(value), 12, 48));
            RenderAndSync(n);
        }
        catch (...)
        {
        }
    }
}

inline void UpdateFormatPanelFromNote(const Note &)
{
    if (g_formatPanel)
        InvalidateRect(g_formatPanel, nullptr, FALSE);
}

inline void HideFormatPanel()
{
    Note *old = g_formatTarget;
    g_formatTarget = nullptr;
    ModernPanel::Cancel();
    ModernPanel::hover = 0;

    if (g_formatPanel)
        ShowWindow(g_formatPanel, SW_HIDE);

    if (IsLiveNote(old))
    {
        RichText::Collapse(*old);
        RenderAndSync(*old);
    }
}

inline bool EnsureFormatPanel();

inline void ShowFormatPanel(Note &n)
{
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
        std::max(static_cast<int>(work.left), static_cast<int>(work.right) - ModernPanel::W));

    y = std::clamp(
        y,
        static_cast<int>(work.top),
        std::max(static_cast<int>(work.top), static_cast<int>(work.bottom) - ModernPanel::H));

    SetWindowPos(
        g_formatPanel,
        HWND_TOPMOST,
        x, y,
        ModernPanel::W,
        ModernPanel::H,
        SWP_SHOWWINDOW);

    SetForegroundWindow(g_formatPanel);
    SetFocus(g_formatPanel);
    UpdateFormatPanelFromNote(n);
}

inline void HandlePanelAction(Note &n, int id)
{
    using namespace ModernPanel;

    if (!id)
        return;

    if (id == Close || id == Done)
    {
        if (id == Done && editingSize)
            Commit(n);

        HideFormatPanel();
        return;
    }

    if (editingSize && id != FontField)
        Commit(n);

    if (id == Remove)
    {
        HideFormatPanel();
        DeleteNote(&n);
        return;
    }

    if (id == AddImage)
    {
        if (!n.imageFile.empty()) return;
        Note *target = &n;
        HideFormatPanel();
        if (IsLiveNote(target)) PaperImage::PickFile(*target);
        return;
    }

    if (id >= TaskColorBase && id < TaskColorBase + 6)
    {
        RichText::Sync(n);
        auto [a,b] = RichText::Selection(n);
        RichText::Remember(n);
        for (auto p : RichText::Paragraphs(n))
            if (RichText::IsBox(n,p.start) &&
                (a==b ? (a>=p.start && a<=p.end) : (a<=p.end && b>p.start)))
                n.richStyles[p.start].highlight = static_cast<uint32_t>(id-TaskColorBase);
        TouchNote(n);
        RenderAndSync(n);
        return;
    }

    if (id == TaskChecklist)
    {
        RichText::ToggleList(n);
        RenderAndSync(n);
        return;
    }

    if (id == FontField)
    {
        editingSize = true;
        replaceInput = true;
        input = RichText::Common(n, &NoteStyle::size)
                    ? std::to_wstring(*RichText::Common(n, &NoteStyle::size))
                    : L"";
        return;
    }

    if (id >= HighlightBase && id < HighlightBase + 6)
    {
        const uint32_t chosen = static_cast<uint32_t>(id - HighlightBase);
        RichText::KeyboardStyle(n, &NoteStyle::highlight, chosen);
        if (!RichText::HasSelection(n))
        {
            // Keep the chosen insertion style without repainting the entire note.
            UpdateFormatPanelFromNote(n);
            return;
        }
    }
    else if (id >= PaperBase && id < PaperBase + COLOR_COUNT)
    {
        n.colorIndex = id - PaperBase;
        TouchNote(n);
    }
    else if (id >= InkBase && id < InkBase + 5)
    {
        RichText::Apply(n, &NoteStyle::ink, Ink(Inks[id - InkBase]));
    }
    else if (id >= FamilyBase && id < FamilyBase + static_cast<int>(std::size(PaperFormat::FONTS)))
    {
        RichText::Apply(n, &NoteStyle::face, id - FamilyBase);
        menu = 0;
    }
    else if (id >= HorizontalBase && id < HorizontalBase + 4)
    {
        RichText::SetAlignment(n, id - HorizontalBase);
    }
    else if (id >= VerticalBase && id < VerticalBase + 3)
    {
        n.verticalAlign = id - VerticalBase;
        TouchNote(n);
    }
    else if (id >= PresetBase && id < PresetBase + 6)
    {
        const auto &preset = PaperFormat::PRESETS[id - PresetBase];
        SetNoteSize(n, preset.width, preset.height);
        RenderAndSync(n);
        return;
    }
    else if (id == FamilyDrop)
    {
        HMENU families = CreatePopupMenu();
        if (!families)
            return;
        const auto current = RichText::Common(n, &NoteStyle::face);
        for (int i = 0; i < int(std::size(PaperFormat::FONTS)); ++i)
            AppendMenuW(families, MF_STRING | (current && *current == i ? MF_CHECKED : 0),
                        FamilyBase + i, PaperFormat::FONTS[i]);
        POINT anchor{24, 229};
        ClientToScreen(g_formatPanel, &anchor);
        const UINT choice = AcrylicMenu::Track(g_formatPanel, families, anchor);
        DestroyMenu(families);
        if (IsLiveNote(&n) && g_formatTarget == &n && choice >= FamilyBase && choice < FamilyBase + std::size(PaperFormat::FONTS))
        {
            RichText::Apply(n, &NoteStyle::face, int(choice) - FamilyBase);
            RenderAndSync(n);
            UpdateFormatPanelFromNote(n);
        }
        return;
    }
    else if (id == FontSmaller)
    {
        auto current = RichText::Common(n, &NoteStyle::size);
        int value = current ? *current : n.fontSize;
        RichText::Apply(n, &NoteStyle::size, std::clamp(value - 1, 12, 48));
    }
    else if (id >= WeightBase && id < WeightBase + 4)
    {
        constexpr int weights[] = {300, 400, 600, 700};
        RichText::Apply(n, &NoteStyle::weight, weights[id - WeightBase]);
    }
    else if (id == DecorUnderline || id == DecorStrike)
    {
        const int desired = id == DecorUnderline ? 1 : 2;
        const auto current = RichText::Common(n, &NoteStyle::decoration);
        RichText::Apply(n, &NoteStyle::decoration, current && *current == desired ? 0 : desired);
    }
    else if (id == FontLarger)
    {
        auto current = RichText::Common(n, &NoteStyle::size);
        int value = current ? *current : n.fontSize;
        RichText::Apply(n, &NoteStyle::size, std::clamp(value + 1, 12, 48));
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

    switch (message)
    {
    case WM_CREATE:
    {
        GdiplusStartupInput startup;

        if (GdiplusStartup(&token, &startup, nullptr) != Ok)
            return -1;

        AcrylicSurface::NoChrome(hwnd);
        AcrylicSurface::Apply(hwnd);
        ApplyPanelRegion(hwnd);

        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);

        const bool glass = AcrylicSurface::Active(hwnd);
        AcrylicSurface::Paint(dc, W, H, [&](Graphics &buffer)
                              {
            if(IsLiveNote(g_formatTarget)) Draw(buffer,*g_formatTarget,glass);
            else buffer.Clear(glass?Color(0,0,0,0):C(White)); });

        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_DWMCOMPOSITIONCHANGED:
    case WM_SETTINGCHANGE:
    {
        AcrylicSurface::Apply(hwnd);
        ApplyPanelRegion(hwnd);

        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_MOUSEMOVE:
    {
        int next = HitAt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));

        if (next != hover)
        {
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
                hover == FontField ? IDC_IBEAM : hover ? IDC_HAND
                                                       : IDC_ARROW));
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
        if (wParam == VK_ESCAPE)
        {
            if (editingSize)
                Cancel();
            else
                HideFormatPanel();
        }
        else if (wParam == VK_RETURN && editingSize && IsLiveNote(g_formatTarget))
        {
            Commit(*g_formatTarget);
        }
        else if (editingSize && wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000))
        {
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

        if (ch == L'\b')
        {
            if (replaceInput)
                input.clear();
            else if (!input.empty())
                input.pop_back();

            replaceInput = false;
        }
        else if (ch >= L'0' && ch <= L'9')
        {
            if (replaceInput)
            {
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
        AcrylicSurface::Clear(hwnd);
        if (token)
        {
            GdiplusShutdown(token);
            token = 0;
        }

        g_formatPanel = nullptr;
        return 0;
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

inline bool EnsureFormatPanel()
{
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
        nullptr);

    return g_formatPanel != nullptr;
}
