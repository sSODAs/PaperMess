#include <windows.h>
#include <commdlg.h>
#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "resource.h"
#include "PaperRotation.h"
#include "PaperMaterial.h"
#include "PaperFormat.h"

// --------------------------------------------------
// Configuration
// --------------------------------------------------

constexpr int DEFAULT_WIDTH  = 280;
constexpr int DEFAULT_HEIGHT = 280;
constexpr int MARGIN = 12;

constexpr int HOTKEY_HIDE = 1;
constexpr int HOTKEY_PASS = 2;
constexpr int HOTKEY_EXIT = 3;
constexpr int HOTKEY_NEW  = 4;

constexpr wchar_t NOTE_CLASS[] =
    L"PaperMessNote";

constexpr wchar_t CONTROLLER_CLASS[] =
    L"PaperMessController";

constexpr wchar_t FORMAT_PANEL_CLASS[] =
    L"PaperMessFormatPanel";

// --------------------------------------------------
// Format panel control IDs
// --------------------------------------------------

constexpr int IDC_PANEL_PAPER_COLOR = 2001;
constexpr int IDC_PANEL_FONT_FAMILY = 2002;
constexpr int IDC_PANEL_FONT_SIZE   = 2003;
constexpr int IDC_PANEL_INK_COLOR   = 2004;
constexpr int IDC_PANEL_H_ALIGN     = 2005;
constexpr int IDC_PANEL_V_ALIGN     = 2006;
constexpr int IDC_PANEL_PRESET      = 2007;
constexpr int IDC_PANEL_WIDTH       = 2008;
constexpr int IDC_PANEL_HEIGHT      = 2009;
constexpr int IDC_PANEL_APPLY_SIZE  = 2010;
constexpr int IDC_PANEL_RESET       = 2011;
constexpr int IDC_PANEL_DELETE      = 2012;
constexpr int IDC_PANEL_CLOSE       = 2013;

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

constexpr int COLOR_COUNT =
    static_cast<int>(std::size(PALETTE));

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

    int width = DEFAULT_WIDTH;
    int height = DEFAULT_HEIGHT;

    int fontSize = 23;
    int fontIndex = 0;
    COLORREF inkColor = RGB(24, 24, 20);

    int horizontalAlign = 0;
    int verticalAlign = 0;

    bool dragging = false;
    bool rotating = false;
    bool resizing = false;

    double angle = 0.0;
    double rotationStart = 0.0;
    double cursorStart = 0.0;

    POINT dragOffset{};
    POINT resizeStart{};
    int resizeStartWidth = DEFAULT_WIDTH;
    int resizeStartHeight = DEFAULT_HEIGHT;
};

HINSTANCE g_instance = nullptr;

std::vector<std::unique_ptr<Note>> g_notes;

bool g_hidden = false;
bool g_clickThrough = false;
bool g_editing = false;

Note* g_activeEditor = nullptr;
Note* g_formatTarget = nullptr;

HWND g_formatPanel = nullptr;
HFONT g_uiFont = nullptr;
HBRUSH g_panelBrush = nullptr;

constexpr size_t MAX_NOTE_LENGTH = 4096;

// --------------------------------------------------
// Forward declarations
// --------------------------------------------------

void CreateNote();
void DeleteNote(Note* note);
void EditNote(Note& note);
void ShowFormatPanel(Note& note);
void EndInlineEdit(Note& note);
void RenderAndSync(Note& note);

// --------------------------------------------------
// Utility
// --------------------------------------------------

bool IsLiveNote(Note* note)
{
    for (const auto& item : g_notes)
    {
        if (item.get() == note)
            return true;
    }

    return false;
}

void ApplyModernCorner(HWND hwnd)
{
    const DWORD preference = 2; // DWMWCP_ROUND

    DwmSetWindowAttribute(
        hwnd,
        33, // DWMWA_WINDOW_CORNER_PREFERENCE
        &preference,
        sizeof(preference)
    );
}

void EnsureUIFont()
{
    if (g_uiFont)
        return;

    g_uiFont = CreateFontW(
        -18, 0, 0, 0,
        FW_NORMAL,
        FALSE, FALSE, FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH,
        L"Segoe UI"
    );
}

void SetChildFont(HWND hwnd)
{
    EnsureUIFont();

    if (g_uiFont)
    {
        SendMessageW(
            hwnd,
            WM_SETFONT,
            reinterpret_cast<WPARAM>(g_uiFont),
            TRUE
        );
    }
}

int CanvasFor(const Note& note)
{
    double diagonal = std::hypot(
        static_cast<double>(note.width),
        static_cast<double>(note.height)
    );

    int canvas =
        static_cast<int>(std::ceil(diagonal + 48.0));

    canvas = std::max(PAPER_CANVAS, canvas);

    if (canvas & 1)
        ++canvas;

    return canvas;
}

void ClampNoteSize(Note& note)
{
    note.width = std::clamp(
        note.width,
        PaperFormat::MIN_SIZE,
        PaperFormat::MAX_SIZE
    );

    note.height = std::clamp(
        note.height,
        PaperFormat::MIN_SIZE,
        PaperFormat::MAX_SIZE
    );

    if (note.width & 1)  ++note.width;
    if (note.height & 1) ++note.height;
}

// --------------------------------------------------
// Shadow sync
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

// --------------------------------------------------
// Rendering
// --------------------------------------------------

bool RenderNote(Note& note)
{
    ClampNoteSize(note);

    const int width = note.width;
    const int height = note.height;
    const int canvas = CanvasFor(note);

    RECT bounds{};

    if (!GetWindowRect(note.hwnd, &bounds))
        return false;

    POINT destination{
        (bounds.left + bounds.right - canvas) / 2,
        (bounds.top + bounds.bottom - canvas) / 2
    };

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
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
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
        if (bitmap) DeleteObject(bitmap);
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

    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            pixels[y * width + x] =
                PaperMaterial::SurfacePixel(
                    paper.body,
                    x,
                    y,
                    width,
                    height,
                    MARGIN
                );
        }
    }

    HFONT font = CreateFontW(
        -note.fontSize, 0, 0, 0,
        FW_SEMIBOLD,
        FALSE, FALSE, FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH,
        PaperFormat::FONTS[note.fontIndex]
    );

    HGDIOBJ oldFont = nullptr;

    if (font)
        oldFont = SelectObject(memoryDC, font);

    SetBkMode(memoryDC, TRANSPARENT);
    SetTextColor(memoryDC, note.inkColor);

    RECT textRect{
        MARGIN + 18,
        MARGIN + 22,
        width - MARGIN - 18,
        height - MARGIN - 18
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

    UINT textFlags =
        PaperFormat::H_FLAGS[note.horizontalAlign] |
        DT_TOP |
        DT_WORDBREAK |
        DT_EDITCONTROL |
        DT_NOPREFIX;

    RECT measured = textRect;

    DrawTextW(
        memoryDC,
        displayText.c_str(),
        -1,
        &measured,
        textFlags | DT_CALCRECT
    );

    int textHeight = measured.bottom - measured.top;
    int freeHeight = std::max(
        0L,
        textRect.bottom - textRect.top - textHeight
    );

    if (note.verticalAlign == 1)
        textRect.top += freeHeight / 2;
    else if (note.verticalAlign == 2)
        textRect.top += freeHeight;

    DrawTextW(
        memoryDC,
        displayText.c_str(),
        -1,
        &textRect,
        textFlags
    );

    GdiFlush();

    for (int y = MARGIN;
         y < height - MARGIN; ++y)
    {
        for (int x = MARGIN;
             x < width - MARGIN; ++x)
        {
            pixels[y * width + x] |= 0xFF000000;
        }
    }

    BOOL result = PaperRotation::Present(
        note.hwnd,
        screenDC,
        pixels,
        width,
        height,
        note.angle,
        canvas,
        &destination
    );

    if (result)
    {
        note.shadowReady =
            PaperMaterial::RenderShadow(
                note.shadow,
                screenDC,
                width,
                height,
                MARGIN,
                note.angle,
                canvas,
                &destination
            );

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

void RenderAndSync(Note& note)
{
    RenderNote(note);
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

    SyncShadow(note);
}

// --------------------------------------------------
// Inline text editing
// --------------------------------------------------

void EndInlineEdit(Note& note)
{
    if (!note.editing)
        return;

    note.editing = false;
    note.selectAll = false;

    if (g_activeEditor == &note)
        g_activeEditor = nullptr;

    RenderAndSync(note);
}

void EditNote(Note& note)
{
    if (g_clickThrough)
        return;

    if (g_activeEditor &&
        g_activeEditor != &note)
    {
        EndInlineEdit(*g_activeEditor);
    }

    BringNoteToFront(note);

    SetForegroundWindow(note.hwnd);
    SetFocus(note.hwnd);

    g_activeEditor = &note;
    note.editing = true;
    note.selectAll = false;

    RenderAndSync(note);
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

        if (last >= 0xD800 &&
            last <= 0xDBFF)
        {
            input.pop_back();
        }
    }

    note.text += input;
    RenderAndSync(note);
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

    RenderAndSync(note);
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
// Format panel helpers
// --------------------------------------------------

void SetNoteSize(Note& note, int width, int height)
{
    int oldWidth = note.width;
    int oldHeight = note.height;

    note.width = width;
    note.height = height;
    ClampNoteSize(note);

    if (!RenderNote(note))
    {
        note.width = oldWidth;
        note.height = oldHeight;
        RenderNote(note);
    }
}

void ResetNoteFormatting(Note& note)
{
    note.fontSize = 23;
    note.fontIndex = 0;
    note.inkColor = RGB(24, 24, 20);
    note.horizontalAlign = 0;
    note.verticalAlign = 0;
    SetNoteSize(note, DEFAULT_WIDTH, DEFAULT_HEIGHT);
}

void FillComboStrings(HWND combo, const wchar_t* const* values, int count)
{
    for (int i = 0; i < count; ++i)
    {
        SendMessageW(
            combo,
            CB_ADDSTRING,
            0,
            reinterpret_cast<LPARAM>(values[i])
        );
    }
}

void FillIntegerCombo(HWND combo, const int* values, int count)
{
    for (int i = 0; i < count; ++i)
    {
        std::wstring text =
            std::to_wstring(values[i]) + L" px";

        SendMessageW(
            combo,
            CB_ADDSTRING,
            0,
            reinterpret_cast<LPARAM>(text.c_str())
        );
    }
}

void FillPresetCombo(HWND combo)
{
    for (const auto& preset : PaperFormat::PRESETS)
    {
        SendMessageW(
            combo,
            CB_ADDSTRING,
            0,
            reinterpret_cast<LPARAM>(preset.name)
        );
    }
}

void UpdateFormatPanelFromNote(const Note& note)
{
    if (!g_formatPanel)
        return;

    SetDlgItemInt(
        g_formatPanel,
        IDC_PANEL_WIDTH,
        note.width,
        FALSE
    );

    SetDlgItemInt(
        g_formatPanel,
        IDC_PANEL_HEIGHT,
        note.height,
        FALSE
    );

    SendDlgItemMessageW(
        g_formatPanel,
        IDC_PANEL_PAPER_COLOR,
        CB_SETCURSEL,
        note.colorIndex,
        0
    );

    SendDlgItemMessageW(
        g_formatPanel,
        IDC_PANEL_FONT_FAMILY,
        CB_SETCURSEL,
        note.fontIndex,
        0
    );

    int sizeIndex = 0;

    for (int i = 0;
         i < static_cast<int>(std::size(PaperFormat::FONT_SIZES));
         ++i)
    {
        if (PaperFormat::FONT_SIZES[i] ==
            note.fontSize)
        {
            sizeIndex = i;
            break;
        }
    }

    SendDlgItemMessageW(
        g_formatPanel,
        IDC_PANEL_FONT_SIZE,
        CB_SETCURSEL,
        sizeIndex,
        0
    );

    SendDlgItemMessageW(
        g_formatPanel,
        IDC_PANEL_H_ALIGN,
        CB_SETCURSEL,
        note.horizontalAlign,
        0
    );

    SendDlgItemMessageW(
        g_formatPanel,
        IDC_PANEL_V_ALIGN,
        CB_SETCURSEL,
        note.verticalAlign,
        0
    );

    int presetIndex = -1;

    for (int i = 0;
         i < static_cast<int>(std::size(PaperFormat::PRESETS));
         ++i)
    {
        if (PaperFormat::PRESETS[i].width ==
                note.width &&
            PaperFormat::PRESETS[i].height ==
                note.height)
        {
            presetIndex = i;
            break;
        }
    }

    SendDlgItemMessageW(
        g_formatPanel,
        IDC_PANEL_PRESET,
        CB_SETCURSEL,
        presetIndex,
        0
    );
}

void HideFormatPanel()
{
    if (g_formatPanel)
        ShowWindow(g_formatPanel, SW_HIDE);

    g_formatTarget = nullptr;
}

void ChooseInkColor(Note& note)
{
    static COLORREF customColors[16]{};

    CHOOSECOLORW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = g_formatPanel;
    dialog.rgbResult = note.inkColor;
    dialog.lpCustColors = customColors;
    dialog.Flags = CC_RGBINIT | CC_FULLOPEN;

    g_editing = true;
    BOOL accepted = ChooseColorW(&dialog);
    g_editing = false;

    if (accepted)
    {
        note.inkColor = dialog.rgbResult;
        RenderAndSync(note);
        UpdateFormatPanelFromNote(note);
    }
}

bool EnsureFormatPanel();

void ShowFormatPanel(Note& note)
{
    if (g_activeEditor)
        EndInlineEdit(*g_activeEditor);

    if (!EnsureFormatPanel())
    {
        MessageBoxW(
            nullptr,
            L"Unable to create format panel.",
            L"PaperMess",
            MB_OK | MB_ICONERROR
        );
        return;
    }

    g_formatTarget = &note;

    BringNoteToFront(note);
    UpdateFormatPanelFromNote(note);

    RECT noteBounds{};
    GetWindowRect(note.hwnd, &noteBounds);

    RECT work{};
    SystemParametersInfoW(
        SPI_GETWORKAREA,
        0,
        &work,
        0
    );

    constexpr int PANEL_W = 320;
    constexpr int PANEL_H = 430;

    int x = noteBounds.right + 12;
    int y = noteBounds.top;

    if (x + PANEL_W > work.right)
        x = std::max(work.left, noteBounds.left - PANEL_W - 12);

    if (y + PANEL_H > work.bottom)
        y = std::max(work.top, work.bottom - PANEL_H);

    SetWindowPos(
        g_formatPanel,
        HWND_TOPMOST,
        x, y,
        PANEL_W, PANEL_H,
        SWP_SHOWWINDOW
    );

    SetForegroundWindow(g_formatPanel);
}

// --------------------------------------------------
// Format panel window
// --------------------------------------------------

void CreateLabel(HWND parent, int x, int y, int w, int h, const wchar_t* text)
{
    HWND control = CreateWindowExW(
        0,
        L"STATIC",
        text,
        WS_CHILD | WS_VISIBLE,
        x, y, w, h,
        parent,
        nullptr,
        g_instance,
        nullptr
    );

    SetChildFont(control);
}

HWND CreateCombo(HWND parent, int id, int x, int y, int w, int h)
{
    HWND control = CreateWindowExW(
        0,
        L"COMBOBOX",
        nullptr,
        WS_CHILD | WS_VISIBLE |
        WS_TABSTOP |
        CBS_DROPDOWNLIST |
        WS_VSCROLL,
        x, y, w, h,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        g_instance,
        nullptr
    );

    SetChildFont(control);
    return control;
}

HWND CreateEdit(HWND parent, int id, int x, int y, int w, int h)
{
    HWND control = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        L"EDIT",
        L"",
        WS_CHILD | WS_VISIBLE |
        WS_TABSTOP |
        ES_AUTOHSCROLL |
        ES_NUMBER,
        x, y, w, h,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        g_instance,
        nullptr
    );

    SetChildFont(control);
    return control;
}

HWND CreateButton(HWND parent, int id, int x, int y, int w, int h, const wchar_t* text)
{
    HWND control = CreateWindowExW(
        0,
        L"BUTTON",
        text,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        x, y, w, h,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        g_instance,
        nullptr
    );

    SetChildFont(control);
    return control;
}

LRESULT CALLBACK FormatPanelProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
        case WM_CREATE:
        {
            if (!g_panelBrush)
            {
                g_panelBrush =
                    CreateSolidBrush(
                        RGB(246, 247, 250)
                    );
            }

            ApplyModernCorner(hwnd);

            CreateLabel(hwnd, 16, 16, 120, 20, L"Paper color");
            HWND paperColor = CreateCombo(hwnd, IDC_PANEL_PAPER_COLOR, 16, 38, 288, 180);
            FillComboStrings(paperColor, reinterpret_cast<const wchar_t* const*>(&PALETTE[0].name), 0);

            for (const auto& paper : PALETTE)
            {
                SendMessageW(
                    paperColor,
                    CB_ADDSTRING,
                    0,
                    reinterpret_cast<LPARAM>(paper.name)
                );
            }

            CreateLabel(hwnd, 16, 74, 120, 20, L"Font family");
            HWND fontFamily = CreateCombo(hwnd, IDC_PANEL_FONT_FAMILY, 16, 96, 180, 180);
            FillComboStrings(
                fontFamily,
                PaperFormat::FONTS,
                static_cast<int>(std::size(PaperFormat::FONTS))
            );

            CreateLabel(hwnd, 212, 74, 92, 20, L"Font size");
            HWND fontSize = CreateCombo(hwnd, IDC_PANEL_FONT_SIZE, 212, 96, 92, 180);
            FillIntegerCombo(
                fontSize,
                PaperFormat::FONT_SIZES,
                static_cast<int>(std::size(PaperFormat::FONT_SIZES))
            );

            CreateLabel(hwnd, 16, 132, 120, 20, L"Text color");
            CreateButton(hwnd, IDC_PANEL_INK_COLOR, 16, 154, 288, 28, L"Choose ink color...");

            CreateLabel(hwnd, 16, 192, 132, 20, L"Horizontal align");
            HWND hAlign = CreateCombo(hwnd, IDC_PANEL_H_ALIGN, 16, 214, 132, 180);
            FillComboStrings(hAlign, PaperFormat::H_ALIGN, 3);

            CreateLabel(hwnd, 172, 192, 132, 20, L"Vertical align");
            HWND vAlign = CreateCombo(hwnd, IDC_PANEL_V_ALIGN, 172, 214, 132, 180);
            FillComboStrings(vAlign, PaperFormat::V_ALIGN, 3);

            CreateLabel(hwnd, 16, 250, 120, 20, L"Paper preset");
            HWND preset = CreateCombo(hwnd, IDC_PANEL_PRESET, 16, 272, 288, 180);
            FillPresetCombo(preset);

            CreateLabel(hwnd, 16, 308, 90, 20, L"Width");
            CreateLabel(hwnd, 140, 308, 90, 20, L"Height");

            CreateEdit(hwnd, IDC_PANEL_WIDTH, 16, 330, 108, 24);
            CreateEdit(hwnd, IDC_PANEL_HEIGHT, 140, 330, 108, 24);
            CreateButton(hwnd, IDC_PANEL_APPLY_SIZE, 260, 330, 44, 24, L"Set");

            CreateLabel(hwnd, 16, 362, 220, 18, L"Tip: Ctrl + Drag = resize");

            CreateButton(hwnd, IDC_PANEL_RESET, 16, 386, 88, 28, L"Reset");
            CreateButton(hwnd, IDC_PANEL_DELETE, 112, 386, 88, 28, L"Delete");
            CreateButton(hwnd, IDC_PANEL_CLOSE, 208, 386, 96, 28, L"Close");

            return 0;
        }

        case WM_COMMAND:
        {
            if (!g_formatTarget ||
                !IsLiveNote(g_formatTarget))
            {
                g_formatTarget = nullptr;
                break;
            }

            Note& note = *g_formatTarget;

            int id = LOWORD(wParam);
            int code = HIWORD(wParam);

            if (code == CBN_SELCHANGE)
            {
                if (id == IDC_PANEL_PAPER_COLOR)
                {
                    note.colorIndex =
                        static_cast<int>(
                            SendDlgItemMessageW(
                                hwnd,
                                IDC_PANEL_PAPER_COLOR,
                                CB_GETCURSEL,
                                0,
                                0
                            )
                        );

                    RenderAndSync(note);
                }
                else if (id == IDC_PANEL_FONT_FAMILY)
                {
                    note.fontIndex =
                        static_cast<int>(
                            SendDlgItemMessageW(
                                hwnd,
                                IDC_PANEL_FONT_FAMILY,
                                CB_GETCURSEL,
                                0,
                                0
                            )
                        );

                    RenderAndSync(note);
                }
                else if (id == IDC_PANEL_FONT_SIZE)
                {
                    int index =
                        static_cast<int>(
                            SendDlgItemMessageW(
                                hwnd,
                                IDC_PANEL_FONT_SIZE,
                                CB_GETCURSEL,
                                0,
                                0
                            )
                        );

                    if (index >= 0 &&
                        index < static_cast<int>(std::size(PaperFormat::FONT_SIZES)))
                    {
                        note.fontSize =
                            PaperFormat::FONT_SIZES[index];

                        RenderAndSync(note);
                    }
                }
                else if (id == IDC_PANEL_H_ALIGN)
                {
                    note.horizontalAlign =
                        static_cast<int>(
                            SendDlgItemMessageW(
                                hwnd,
                                IDC_PANEL_H_ALIGN,
                                CB_GETCURSEL,
                                0,
                                0
                            )
                        );

                    RenderAndSync(note);
                }
                else if (id == IDC_PANEL_V_ALIGN)
                {
                    note.verticalAlign =
                        static_cast<int>(
                            SendDlgItemMessageW(
                                hwnd,
                                IDC_PANEL_V_ALIGN,
                                CB_GETCURSEL,
                                0,
                                0
                            )
                        );

                    RenderAndSync(note);
                }
                else if (id == IDC_PANEL_PRESET)
                {
                    int index =
                        static_cast<int>(
                            SendDlgItemMessageW(
                                hwnd,
                                IDC_PANEL_PRESET,
                                CB_GETCURSEL,
                                0,
                                0
                            )
                        );

                    if (index >= 0 &&
                        index < static_cast<int>(std::size(PaperFormat::PRESETS)))
                    {
                        const auto& preset =
                            PaperFormat::PRESETS[index];

                        SetNoteSize(
                            note,
                            preset.width,
                            preset.height
                        );

                        UpdateFormatPanelFromNote(note);
                    }
                }

                return 0;
            }

            if (code == BN_CLICKED)
            {
                switch (id)
                {
                    case IDC_PANEL_INK_COLOR:
                        ChooseInkColor(note);
                        return 0;

                    case IDC_PANEL_APPLY_SIZE:
                    {
                        BOOL okW = FALSE;
                        BOOL okH = FALSE;

                        UINT width = GetDlgItemInt(
                            hwnd,
                            IDC_PANEL_WIDTH,
                            &okW,
                            FALSE
                        );

                        UINT height = GetDlgItemInt(
                            hwnd,
                            IDC_PANEL_HEIGHT,
                            &okH,
                            FALSE
                        );

                        if (okW && okH)
                        {
                            SetNoteSize(
                                note,
                                static_cast<int>(width),
                                static_cast<int>(height)
                            );

                            UpdateFormatPanelFromNote(note);
                        }

                        return 0;
                    }

                    case IDC_PANEL_RESET:
                        ResetNoteFormatting(note);
                        UpdateFormatPanelFromNote(note);
                        return 0;

                    case IDC_PANEL_DELETE:
                        DeleteNote(&note);
                        HideFormatPanel();
                        return 0;

                    case IDC_PANEL_CLOSE:
                        HideFormatPanel();
                        return 0;
                }
            }

            break;
        }

        case WM_CTLCOLORSTATIC:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(45, 48, 56));
            return reinterpret_cast<INT_PTR>(g_panelBrush);
        }

        case WM_ERASEBKGND:
        {
            RECT rc{};
            GetClientRect(hwnd, &rc);

            FillRect(
                reinterpret_cast<HDC>(wParam),
                &rc,
                g_panelBrush
            );

            return 1;
        }

        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);

            RECT rc{};
            GetClientRect(hwnd, &rc);

            FillRect(dc, &rc, g_panelBrush);

            HPEN pen = CreatePen(
                PS_SOLID,
                1,
                RGB(220, 224, 230)
            );

            HGDIOBJ oldPen = SelectObject(dc, pen);
            HGDIOBJ oldBrush =
                SelectObject(dc, GetStockObject(NULL_BRUSH));

            Rectangle(dc, 0, 0, rc.right, rc.bottom);

            SelectObject(dc, oldBrush);
            SelectObject(dc, oldPen);
            DeleteObject(pen);

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;
    }

    return DefWindowProcW(
        hwnd,
        message,
        wParam,
        lParam
    );
}

bool EnsureFormatPanel()
{
    if (g_formatPanel)
        return true;

    g_formatPanel = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        FORMAT_PANEL_CLASS,
        L"PaperMess Format",
        WS_POPUP,
        CW_USEDEFAULT, CW_USEDEFAULT,
        320, 430,
        nullptr,
        nullptr,
        g_instance,
        nullptr
    );

    return g_formatPanel != nullptr;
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
            reinterpret_cast<CREATESTRUCTW*>(lParam);

        auto* note =
            static_cast<Note*>(create->lpCreateParams);

        SetWindowLongPtrW(
            hwnd,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(note)
        );
    }

    auto* note =
        reinterpret_cast<Note*>(
            GetWindowLongPtrW(hwnd, GWLP_USERDATA)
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

            if (wParam & MK_CONTROL)
            {
                note->resizing = true;
                note->dragging = false;
                note->rotating = false;
                note->resizeStart = cursor;
                note->resizeStartWidth = note->width;
                note->resizeStartHeight = note->height;
                SetCapture(hwnd);
                return 0;
            }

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
                note->cursorStart = std::atan2(dy, dx);
            }

            SetCapture(hwnd);
            return 0;
        }

        case WM_MOUSEMOVE:
        {
            if (note->resizing)
            {
                POINT cursor{};
                GetCursorPos(&cursor);

                double dx =
                    cursor.x - note->resizeStart.x;

                double dy =
                    cursor.y - note->resizeStart.y;

                double c = std::cos(note->angle);
                double s = std::sin(note->angle);

                double localX = c * dx + s * dy;
                double localY = -s * dx + c * dy;

                int width =
                    note->resizeStartWidth +
                    static_cast<int>(
                        std::lround(localX * 2.0)
                    );

                int height =
                    note->resizeStartHeight +
                    static_cast<int>(
                        std::lround(localY * 2.0)
                    );

                SetNoteSize(*note, width, height);

                if (g_formatTarget == note)
                    UpdateFormatPanelFromNote(*note);

                return 0;
            }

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
                    SWP_NOSIZE | SWP_NOACTIVATE
                );
            }

            return 0;
        }

        case WM_LBUTTONUP:
        {
            note->dragging = false;
            note->rotating = false;
            note->resizing = false;

            if (GetCapture() == hwnd)
                ReleaseCapture();

            return 0;
        }

        case WM_LBUTTONDBLCLK:
        {
            note->dragging = false;
            note->rotating = false;
            note->resizing = false;

            if (GetCapture() == hwnd)
                ReleaseCapture();

            if (!(wParam & (MK_SHIFT | MK_CONTROL)))
                EditNote(*note);

            return 0;
        }

        case WM_CAPTURECHANGED:
            note->dragging = false;
            note->rotating = false;
            note->resizing = false;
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
                RenderAndSync(*note);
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
            ShowFormatPanel(*note);
            return 0;

        case WM_CLOSE:
            DeleteNote(note);
            return 0;

        case WM_WINDOWPOSCHANGED:
            SyncShadow(*note);
            break;

        case WM_NCDESTROY:
            if (g_activeEditor == note)
                g_activeEditor = nullptr;

            if (g_formatTarget == note)
                g_formatTarget = nullptr;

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
        static_cast<int>(g_notes.size() % COLOR_COUNT);

    POINT position{};
    GetCursorPos(&position);

    position.x += 20;
    position.y += 20;

    int canvas = CanvasFor(*note);

    note->hwnd = CreateWindowExW(
        WS_EX_LAYERED |
        WS_EX_TOPMOST |
        WS_EX_TOOLWINDOW |
        (g_clickThrough ? WS_EX_TRANSPARENT : 0),
        NOTE_CLASS,
        L"PaperMess Note",
        WS_POPUP,
        position.x - (canvas - note->width) / 2,
        position.y - (canvas - note->height) / 2,
        canvas,
        canvas,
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
        position.x - (canvas - note->width) / 2,
        position.y - (canvas - note->height) / 2,
        canvas,
        canvas,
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

    HWND hwnd = note->hwnd;
    HWND shadow = note->shadow;

    g_notes.push_back(std::move(note));

    if (!g_hidden)
    {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        ShowWindow(shadow, SW_SHOWNOACTIVATE);
    }

    RenderAndSync(*g_notes.back());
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

    if (g_activeEditor == note)
        g_activeEditor = nullptr;

    if (g_formatTarget == note)
        HideFormatPanel();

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

    if (g_hidden)
        HideFormatPanel();

    for (auto& note : g_notes)
    {
        note->dragging = false;
        note->rotating = false;
        note->resizing = false;

        if (g_hidden)
        {
            ShowWindow(note->hwnd, SW_HIDE);
            ShowWindow(note->shadow, SW_HIDE);
        }
        else
        {
            ShowWindow(note->hwnd, SW_SHOWNOACTIVATE);
            ShowWindow(note->shadow, SW_SHOWNOACTIVATE);
            RenderAndSync(*note);
        }
    }
}

void ToggleClickThrough()
{
    g_clickThrough = !g_clickThrough;

    if (GetCapture())
        ReleaseCapture();

    HideFormatPanel();

    for (auto& note : g_notes)
    {
        note->dragging = false;
        note->rotating = false;
        note->resizing = false;

        LONG_PTR style =
            GetWindowLongPtrW(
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
// Controller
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
        hwnd,
        message,
        wParam,
        lParam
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
    EnsureUIFont();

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

    HideFormatPanel();

    for (auto& note : g_notes)
    {
        if (IsWindow(note->hwnd))
            DestroyWindow(note->hwnd);
    }

    g_notes.clear();

    if (IsWindow(g_formatPanel))
        DestroyWindow(g_formatPanel);

    if (IsWindow(controller))
        DestroyWindow(controller);

    if (g_uiFont)
        DeleteObject(g_uiFont);

    if (g_panelBrush)
        DeleteObject(g_panelBrush);

    return result == -1 ? 1 : 0;
}
