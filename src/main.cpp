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
#include "PaperMesh.h"
#include "PaperInteraction.h"
#include "PaperPeel.h"
#include "PaperFormat.h"
#include "PaperPersistence.h"
#include "PaperBenchmark.h"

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

struct NoteStyle
{
    int size;
    int face;
    COLORREF ink;
    bool operator==(const NoteStyle&) const = default;
};

// Durable note state: no HWND, renderer or active gesture is required.
struct NoteData
{
    std::wstring text;
    std::vector<NoteStyle> richStyles;
    std::vector<int> paragraphStyles;
    int colorIndex = 0;
    int width = DEFAULT_WIDTH;
    int height = DEFAULT_HEIGHT;
    int fontSize = 16;
    int fontIndex = 0;
    COLORREF inkColor = RGB(24, 24, 20);
    int horizontalAlign = 0;
    int verticalAlign = 0;
    POINT center{};
    // Session-only display intent; durable storage arrives with folders.
    bool wantsView = true;
    double angle = 0.0;
    double restCurvature = 0.0;
};

// Runtime presentation only. Resetting this must not erase NoteData.
struct NoteView
{
    HWND hwnd = nullptr;
    HWND shadow = nullptr;
    bool shadowReady = false;
    bool editing = false;
    size_t anchor = 0;
    size_t caret = 0;
    bool selectingText = false;
    bool dragging = false;
    bool rotating = false;
    bool resizing = false;
    PaperInteraction::Grip resizeGrip = PaperInteraction::Grip::Outside;
    double dragPull = 0.0;
    PaperInteraction::Motion dragMotion;
    ULONGLONG dragClock = 0;
    PaperBending::State bending;
    PaperPeel::State peel;
    ULONGLONG bendingClock = 0;
    double rotationStart = 0.0;
    double cursorStart = 0.0;
    POINT dragOffset{};
    POINT resizeStart{};
    int resizeStartWidth = DEFAULT_WIDTH;
    int resizeStartHeight = DEFAULT_HEIGHT;
};

// Compatibility facade: existing renderer and RichText can keep field access.
struct Note : NoteData, NoteView {};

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
bool SaveWorkspace();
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
        static_cast<int>(std::ceil(diagonal + 96.0));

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

#include "RichText.h"

#include "RichText.h"

bool RenderNote(Note& note)
{
    PaperBenchmark::Scope perf(PaperBenchmark::Kind::Render);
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

    if (!RichText::Draw(memoryDC, note, pixels))
    {
        OutputDebugStringW(L"PaperMess: Rich text renderer failed; using plain text.\n");
        HFONT fallback = CreateFontW(-note.fontSize, 0, 0, 0, FW_SEMIBOLD,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH,
            PaperFormat::FONTS[note.fontIndex]);
        HGDIOBJ oldFont = fallback ? SelectObject(memoryDC, fallback) : nullptr;
        SetBkMode(memoryDC, TRANSPARENT);
        SetTextColor(memoryDC, note.inkColor);
        RECT textRect = RichText::TextRect(note);
        DrawTextW(memoryDC, note.text.c_str(), -1, &textRect,
            DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        if (fallback) { SelectObject(memoryDC, oldFont); DeleteObject(fallback); }
    }
    GdiFlush();

    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            if (x < MARGIN || y < MARGIN || x >= width-MARGIN || y >= height-MARGIN)
                pixels[y*width+x] = 0;
            else
                pixels[y*width+x] |= 0xFF000000u;

    BOOL result = FALSE;
    if (PaperBending::Curved(note.bending))
    {
        result = PaperMesh::Present(
            note.hwnd, note.shadow, screenDC, pixels,
            width, height, MARGIN, note.bending,
            note.angle, canvas, &destination, note.shadowReady
        );
    }
    else
    {
        // Keep the validated flat-paper path intact.
        result = PaperRotation::Present(
            note.hwnd, screenDC, pixels, width, height,
            note.angle, canvas, &destination
        );
        if (result)
            note.shadowReady = PaperMaterial::RenderShadow(
                note.shadow, screenDC, width, height, MARGIN,
                note.angle, canvas, &destination
            );
    }
    if (result) SyncShadow(note);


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

// One timer per moving note; idle notes do not render continuously.
constexpr UINT_PTR BENDING_TIMER = 0x4101;
constexpr UINT BENDING_FRAME_MS = 33;

void StopBendingTimer(Note& note)
{
    KillTimer(note.hwnd, BENDING_TIMER);
    note.bendingClock = 0;
}

void StartBendingTimer(Note& note)
{
    if (!PaperPeel::NeedsTick(note.peel, note.bending) || note.bendingClock != 0)
        return;
    note.bendingClock = GetTickCount64();
    if (!SetTimer(note.hwnd, BENDING_TIMER, BENDING_FRAME_MS, nullptr))
    {
        note.bendingClock = 0;
        PaperPeel::Cancel(note.peel, note.bending);
        RenderNote(note);
    }
}

void TickBending(Note& note)
{
    if (!PaperPeel::NeedsTick(note.peel, note.bending))
    {
        StopBendingTimer(note);
        return;
    }
    if (!IsWindowVisible(note.hwnd))
    {
        PaperPeel::Cancel(note.peel, note.bending);
        StopBendingTimer(note);
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const double dt = (now - note.bendingClock) * 0.001;
    note.bendingClock = now;
    const auto previous = note.bending;
    {
        PaperBenchmark::Scope perf(PaperBenchmark::Kind::Physics);
        PaperPeel::Advance(note.peel, note.bending, dt);
    }
    if (previous.angle != note.bending.angle || previous.lift != note.bending.lift)
    {
        if (!RenderNote(note))
        {
            PaperPeel::Cancel(note.peel, note.bending);
            RenderNote(note);
            StopBendingTimer(note);
            OutputDebugStringW(L"PaperMess: peel/bending frame failed; restored rest state.\n");
            return;
        }
    }
    if (!PaperPeel::NeedsTick(note.peel, note.bending))
        StopBendingTimer(note);
}

PaperInteraction::Grip GripAt(const Note& note, POINT cursor)
{
    RECT bounds{};
    if (!GetWindowRect(note.hwnd, &bounds)) return PaperInteraction::Grip::Outside;
    const double dx=cursor.x-(bounds.left+bounds.right-1)*.5;
    const double dy=cursor.y-(bounds.top+bounds.bottom-1)*.5;
    const double c=std::cos(note.angle), s=std::sin(note.angle);
    const double x=c*dx+s*dy+(note.width-1)*.5;
    const double projectedY=-s*dx+c*dy+(note.height-1)*.5;
    const double y=PaperBending::UnprojectY(projectedY,note.height,MARGIN,note.bending);
    return PaperInteraction::Classify(x,y,note.width,note.height,MARGIN);
}

LPCWSTR GripCursor(PaperInteraction::Grip grip, double angle)
{
    using namespace PaperInteraction;
    if (IsResize(grip)) {
        switch(CursorAxis(grip,angle)) {
            case 0: return IDC_SIZEWE;
            case 1: return IDC_SIZENWSE;
            case 2: return IDC_SIZENS;
            default: return IDC_SIZENESW;
        }
    }
    return IDC_ARROW;
}

// Monochrome custom rotate cursor: black curved arrow with white outline.
HCURSOR g_rotateCursor = nullptr;
HCURSOR RotateCursor()
{
    if (g_rotateCursor) return g_rotateCursor;
    std::array<BYTE,128> andMask{}, xorMask{};
    andMask.fill(0xff);
    struct P { double x,y; };
    std::array<P,35> points{};
    constexpr double pi=3.14159265358979323846;
    for (int i=0;i<=32;++i) {
        const double a=(-140.0+260.0*i/32.0)*pi/180.0;
        points[i]={15.5+9.0*std::cos(a),15.5+9.0*std::sin(a)};
    }
    const P tip=points[32];
    const double a=120.0*pi/180.0;
    const P tangent{-std::sin(a),std::cos(a)};
    const P normal{-tangent.y,tangent.x};
    points[33]={tip.x-5.0*tangent.x+3.5*normal.x,tip.y-5.0*tangent.y+3.5*normal.y};
    points[34]={tip.x-5.0*tangent.x-3.5*normal.x,tip.y-5.0*tangent.y-3.5*normal.y};
    auto distance=[](double x,double y,P u,P v) {
        const double dx=v.x-u.x,dy=v.y-u.y;
        const double t=std::clamp(((x-u.x)*dx+(y-u.y)*dy)/(dx*dx+dy*dy),0.,1.);
        return std::hypot(x-u.x-t*dx,y-u.y-t*dy);
    };
    for(int y=0;y<32;++y) for(int x=0;x<32;++x) {
        double d=100.;
        for(int i=0;i<32;++i) d=std::min(d,distance(x,y,points[i],points[i+1]));
        d=std::min(d,distance(x,y,tip,points[33]));
        d=std::min(d,distance(x,y,tip,points[34]));
        if(d<=2.4) {
            const int index=y*4+x/8;
            const BYTE bit=static_cast<BYTE>(0x80u>>(x%8));
            andMask[index]&=static_cast<BYTE>(~bit);
            if(d>1.15) xorMask[index]|=bit;
        }
    }
    g_rotateCursor=CreateCursor(g_instance,16,16,32,32,andMask.data(),xorMask.data());
    return g_rotateCursor ? g_rotateCursor : LoadCursorW(nullptr,IDC_CROSS);
}

void ResetDragMotion(Note& note)
{
    note.dragMotion.Reset();
    note.dragPull=0.0;
    note.dragClock=GetTickCount64();
}

void ApplyDragFlex(Note& note,double dx,double dy)
{
    const ULONGLONG now=GetTickCount64();
    const double elapsed=note.dragClock ? (now-note.dragClock)*.001 : 1./60.;
    note.dragClock=now;
    const double distance=note.dragMotion.Sample(dx,dy,elapsed);
    PaperBending::Impulse(note.bending,distance);
    StartBendingTimer(note);
}

// Ordinary movement is immediate. Adhesion is a visual/physical response,
// never a gate that delays the window following the mouse.
void ApplyMovePeel(Note& note,double dx,double dy)
{
    const double distance=std::hypot(dx,dy);
    if (distance<=0.) return;
    const double height=note.height-2.0*MARGIN;
    note.dragPull=std::min(note.dragPull+distance,PaperPeel::PullThreshold(height));
    if (note.dragPull>=3.0) {
        if (note.peel.stage==PaperPeel::Stage::Reattaching)
            PaperPeel::Cancel(note.peel,note.bending);
        if (note.peel.stage==PaperPeel::Stage::Attached)
            PaperPeel::Begin(note.peel,note.bending);
        if (note.peel.stage==PaperPeel::Stage::Peeling) {
            const auto previous=note.bending.angle;
            PaperPeel::Pull(note.peel,note.bending,note.dragPull,height);
            if (previous!=note.bending.angle && !RenderNote(note)) {
                PaperPeel::Cancel(note.peel,note.bending);
                RenderNote(note);
            }
        }
    }
    ApplyDragFlex(note,dx,dy);
}

void FinishPeelGesture(Note& note)
{
    if (!PaperPeel::Holding(note.peel)) return;
    PaperPeel::Release(note.peel,note.bending);
    StartBendingTimer(note);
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
    if (!note.editing) return;
    note.editing = false;
    note.selectingText = false;
    if (g_formatTarget != &note) RichText::Collapse(note);
    if (g_activeEditor == &note) g_activeEditor = nullptr;
    if (GetCapture() == note.hwnd) ReleaseCapture();
    RenderAndSync(note);
}

void EditNote(Note& note)
{
    if (g_clickThrough) return;
    if (g_activeEditor && g_activeEditor != &note) EndInlineEdit(*g_activeEditor);
    BringNoteToFront(note);
    SetForegroundWindow(note.hwnd);
    SetFocus(note.hwnd);
    if (GetFocus() != note.hwnd) return;
    if (!note.editing) note.anchor = note.caret = note.text.size();
    g_activeEditor = &note;
    note.editing = true;
    RenderAndSync(note);
}

void InsertNoteText(Note& note, const std::wstring& value)
{
    if (value.empty()) return;
    RichText::Replace(note, value);
    RenderAndSync(note);
}

void DeleteLastCharacter(Note& note)
{
    RichText::Erase(note, false);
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
    note.fontSize = 16;
    note.fontIndex = 0;
    note.inkColor = RGB(24, 24, 20);
    note.horizontalAlign = 0;
    note.verticalAlign = 0;
    SetNoteSize(note, DEFAULT_WIDTH, DEFAULT_HEIGHT);
}

#include "ModernPanel.h"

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
        case WM_SETCURSOR:
        {
            if (LOWORD(lParam)==HTCLIENT) {
                POINT cursor{}; GetCursorPos(&cursor);
                using namespace PaperInteraction;
                const bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
                const bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
                HCURSOR cursorHandle=LoadCursorW(nullptr,IDC_ARROW);
                if (note->editing) cursorHandle=LoadCursorW(nullptr,IDC_IBEAM);
                else if (note->resizing) cursorHandle=LoadCursorW(nullptr,GripCursor(note->resizeGrip,note->angle));
                else if (note->rotating) cursorHandle=RotateCursor();
                else if (note->dragging || PaperPeel::Holding(note->peel)) { /* normal arrow */ }
                else if (ctrl && !shift) cursorHandle=LoadCursorW(nullptr,GripCursor(GripAt(*note,cursor),note->angle));
                else if (shift && !ctrl) cursorHandle=RotateCursor();
                SetCursor(cursorHandle);
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN:
        {
            if (note->editing)
            {
                POINT p{}; GetCursorPos(&p);
                size_t hit = RichText::Hit(*note, p);
                if (!(wParam & MK_SHIFT)) note->anchor = hit;
                note->caret = hit;
                note->selectingText = true;
                SetCapture(hwnd);
                RenderAndSync(*note);
                return 0;
            }

            if (g_activeEditor)
                EndInlineEdit(*g_activeEditor);

            BringNoteToFront(*note);

            if (PaperPeel::Holding(note->peel)) return 0;

            // Preserve the original rest-shape shortcut, except during reattachment.
            if ((wParam & (MK_CONTROL | MK_SHIFT)) == (MK_CONTROL | MK_SHIFT))
            {
                if (note->peel.stage == PaperPeel::Stage::Attached) {
                    PaperBending::Cycle(note->bending);
                    StartBendingTimer(*note);
                }
                return 0;
            }

            POINT cursor{};
            RECT window{};

            GetCursorPos(&cursor);
            GetWindowRect(hwnd, &window);

            note->dragOffset.x =
                cursor.x - window.left;

            note->dragOffset.y =
                cursor.y - window.top;

            using namespace PaperInteraction;
            const Grip grip=GripAt(*note,cursor);
            const bool ctrl=(wParam & MK_CONTROL)!=0;
            const bool shift=(wParam & MK_SHIFT)!=0;
            ResetDragMotion(*note);
            if (ctrl)
            {
                // Ctrl outside the resize edges and corners does nothing.
                if (!IsResize(grip)) return 0;
                note->resizeGrip=grip;
                note->resizing = true;
                note->dragging = false;
                note->rotating = false;
                note->resizeStart = cursor;
                note->resizeStartWidth = note->width;
                note->resizeStartHeight = note->height;
                SetCapture(hwnd);
                return 0;
            }

            note->rotating = shift;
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
            if (note->selectingText)
            {
                POINT p{}; GetCursorPos(&p);
                size_t hit = RichText::Hit(*note, p);
                if (hit != note->caret) { note->caret = hit; RenderAndSync(*note); }
                return 0;
            }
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

                const auto delta=PaperInteraction::ResizeDelta(note->resizeGrip,localX,localY);
                const int width=note->resizeStartWidth+static_cast<int>(std::lround(delta.width));
                const int height=note->resizeStartHeight+static_cast<int>(std::lround(delta.height));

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

                RECT previous{};
                GetWindowRect(hwnd, &previous);
                const int x = cursor.x - note->dragOffset.x;
                const int y = cursor.y - note->dragOffset.y;
                const double dx = double(x) - previous.left;
                const double dy = double(y) - previous.top;
                if (SetWindowPos(hwnd, HWND_TOPMOST, x, y, 0, 0,
                                 SWP_NOSIZE | SWP_NOACTIVATE))
                {
                    // Move first; peel and flex are driven by the same gesture.
                    ApplyMovePeel(*note,dx,dy);
                }
            }

            return 0;
        }

        case WM_LBUTTONUP:
        {
            ResetDragMotion(*note);
            FinishPeelGesture(*note);
            note->selectingText = false;
            note->dragging = false;
            note->rotating = false;
            note->resizing = false;

            if (GetCapture() == hwnd)
                ReleaseCapture();

            return 0;
        }

        case WM_LBUTTONDBLCLK:
        {
            if (PaperPeel::Holding(note->peel)) {
                FinishPeelGesture(*note);
                if (GetCapture()==hwnd) ReleaseCapture();
                return 0;
            }
            note->dragging = false;
            note->rotating = false;
            note->resizing = false;

            if (GetCapture() == hwnd)
                ReleaseCapture();

            if (!(wParam & (MK_SHIFT | MK_CONTROL)))
            {
                EditNote(*note);
                if (note->editing)
                {
                    POINT p{}; GetCursorPos(&p);
                    note->anchor = note->caret = RichText::Hit(*note, p);
                    RenderAndSync(*note);
                }
            }

            return 0;
        }

        case WM_TIMER:
            if (wParam == BENDING_TIMER)
            {
                TickBending(*note);
                return 0;
            }
            break;

        case WM_CANCELMODE:
            note->dragging = note->rotating = note->resizing = false;
            note->selectingText = false;
            ResetDragMotion(*note);
            FinishPeelGesture(*note);
            if (GetCapture()==hwnd) ReleaseCapture();
            return 0;

        case WM_CAPTURECHANGED:
            ResetDragMotion(*note);
            FinishPeelGesture(*note);
            note->selectingText = false;
            note->dragging = false;
            note->rotating = false;
            note->resizing = false;
            return 0;

        case WM_KEYDOWN:
        {
            if (!note->editing) break;
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (wParam == VK_ESCAPE) { EndInlineEdit(*note); return 0; }
            if (ctrl && !alt && wParam == 'A')
            { note->anchor = 0; note->caret = note->text.size(); RenderAndSync(*note); return 0; }
            if (ctrl && !alt && wParam == 'V') { PasteNoteText(*note); return 0; }
            if (ctrl && !alt && (wParam == 'C' || wParam == 'X'))
            { bool copied = RichText::Copy(*note); if (wParam == 'X' && copied) { RichText::Replace(*note,L""); RenderAndSync(*note); } return 0; }
            if (wParam == VK_DELETE) { RichText::Erase(*note,true); RenderAndSync(*note); return 0; }
            if (wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_HOME || wParam == VK_END)
            {
                auto [a,b] = RichText::Selection(*note);
                size_t next = note->caret;
                if (wParam == VK_LEFT) next = !shift && a!=b ? a : RichText::Previous(*note,next);
                if (wParam == VK_RIGHT) next = !shift && a!=b ? b : RichText::Next(*note,next);
                if (wParam == VK_HOME) { size_t pos = next ? note->text.rfind(L'\n',next-1) : std::wstring::npos; next = pos==std::wstring::npos ? 0 : pos+1; }
                if (wParam == VK_END) { size_t pos = note->text.find(L'\n',next); next = pos==std::wstring::npos ? note->text.size() : pos; }
                note->caret = next; if (!shift) note->anchor = next;
                RenderAndSync(*note); return 0;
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
            FinishPeelGesture(*note);
            if (GetCapture()==hwnd) ReleaseCapture();
            ShowFormatPanel(*note);
            return 0;

        case WM_QUERYENDSESSION:
            SaveWorkspace();
            return TRUE;
        case WM_ENDSESSION:
            if (wParam) SaveWorkspace();
            return 0;
        case WM_CLOSE:
            DeleteNote(note);
            return 0;

        case WM_WINDOWPOSCHANGED:
        {
            RECT bounds{};
            if (GetWindowRect(hwnd,&bounds)) {
                note->center={LONG((int64_t(bounds.left)+bounds.right)/2),
                              LONG((int64_t(bounds.top)+bounds.bottom)/2)};
            }
            SyncShadow(*note);
        }
            break;

        case WM_NCDESTROY:
            StopBendingTimer(*note);
            if (g_activeEditor == note)
                g_activeEditor = nullptr;

            if (g_formatTarget == note)
                g_formatTarget = nullptr;

            note->editing = false;
            note->selectingText = false;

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
            note->hwnd=nullptr;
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

// Synchronize the durable model before releasing its presentation.
bool SnapshotNoteView(Note& note)
{
    if (!note.hwnd) return !note.shadow; // NoteData is authoritative while detached.
    if (!IsWindow(note.hwnd)) return false;
    RECT bounds{};
    if (!GetWindowRect(note.hwnd,&bounds)) return false;
    note.center={LONG((int64_t(bounds.left)+bounds.right)/2),
                 LONG((int64_t(bounds.top)+bounds.bottom)/2)};
    note.restCurvature=note.peel.stage==PaperPeel::Stage::Attached
        ? note.bending.rest : note.peel.savedRest;
    return true;
}

bool DetachNoteView(Note& note)
{
    if (!note.hwnd) return !note.shadow;
    if (!SnapshotNoteView(note)) return false;
    if (g_formatTarget==&note) HideFormatPanel();
    if (g_activeEditor==&note) EndInlineEdit(note);
    if (GetCapture()==note.hwnd) ReleaseCapture();
    StopBendingTimer(note);
    HWND hwnd=note.hwnd;
    if (!DestroyWindow(hwnd)) return false;
    // WM_NCDESTROY owns shadow destruction and clears the HWND.
    if (note.hwnd || note.shadow) return false;
    static_cast<NoteView&>(note)=NoteView{};
    return true;
}

bool AttachNoteView(Note& note)
{
    if (note.hwnd || note.shadow) return false;
    static_cast<NoteView&>(note)=NoteView{};
    note.anchor=note.caret=note.text.size();
    note.bending.rest=note.restCurvature;
    PaperBending::Snap(note.bending);
    const POINT center=note.center;
    const int canvas=CanvasFor(note);
    note.hwnd=CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
        (g_clickThrough ? WS_EX_TRANSPARENT : 0),
        NOTE_CLASS,L"PaperMess Note",WS_POPUP,
        center.x-canvas/2,center.y-canvas/2,canvas,canvas,
        nullptr,nullptr,g_instance,&note);
    if (!note.hwnd) return false;
    note.shadow=CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
        WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
        L"STATIC",L"PaperMess Shadow",WS_POPUP,
        center.x-canvas/2,center.y-canvas/2,canvas,canvas,
        nullptr,nullptr,g_instance,nullptr);
    if (!note.shadow) {
        DestroyWindow(note.hwnd);
        return false;
    }
    if (!g_hidden) {
        ShowWindow(note.hwnd,SW_SHOWNOACTIVATE);
        ShowWindow(note.shadow,SW_SHOWNOACTIVATE);
    }
    if (!RenderNote(note)) {
        DestroyWindow(note.hwnd);
        return false;
    }
    return true;
}

bool CreateNoteWindow(std::unique_ptr<Note> note, POINT center)
{
    note->center=center;
    g_notes.push_back(std::move(note));
    if (g_hidden || !g_notes.back()->wantsView) return true;
    if (!AttachNoteView(*g_notes.back())) {
        // Do not destroy the entity while a failed window still references it.
        if (!g_notes.back()->hwnd && !g_notes.back()->shadow) g_notes.pop_back();
        MessageBoxW(nullptr,L"Unable to create note view.",L"PaperMess",MB_OK|MB_ICONERROR);
        return false;
    }
    return true;
}

void CreateNote()
{
    if (g_notes.size() >= PaperPersistence::MAX_NOTES) {
        MessageBoxW(nullptr,L"Workspace note limit reached.",L"PaperMess",MB_OK|MB_ICONWARNING);
        return;
    }
    auto note = std::make_unique<Note>();
    note->colorIndex=static_cast<int>(g_notes.size()%COLOR_COUNT);
    POINT center{};GetCursorPos(&center);
    center.x+=20+note->width/2;
    center.y+=20+note->height/2;
    CreateNoteWindow(std::move(note),center);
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

    if (!DetachNoteView(**it)) {
        OutputDebugStringW(L"PaperMess: unable to detach note; delete canceled.\n");
        return;
    }
    g_notes.erase(it);
}

// --------------------------------------------------
// Global controls
// --------------------------------------------------

// Preserve detached registry slots; replace live slots with actual bottom-to-top
// window order. Detached entities never participate in Win32 enumeration.
bool OrderedNotes(std::vector<Note*>& ordered)
{
    std::vector<Note*> live;
    size_t expected=0;
    for (const auto& n:g_notes) if(n->hwnd) ++expected;
    if (expected) {
        for (HWND h=GetTopWindow(nullptr);h;h=GetWindow(h,GW_HWNDNEXT)) {
            auto it=std::find_if(g_notes.begin(),g_notes.end(),[&](const auto& n){return n->hwnd==h;});
            if(it!=g_notes.end()) live.push_back(it->get());
        }
        if(live.size()!=expected) return false;
        std::reverse(live.begin(),live.end());
    }
    ordered.clear();ordered.reserve(g_notes.size());size_t i=0;
    for(const auto& n:g_notes) ordered.push_back(n->hwnd?live[i++]:n.get());
    return true;
}

bool RememberNoteOrder()
{
    std::vector<Note*> ordered;
    if(!OrderedNotes(ordered)) return false;
    for(size_t i=0;i<ordered.size();++i) {
        auto it=std::find_if(g_notes.begin()+i,g_notes.end(),[&](const auto& n){return n.get()==ordered[i];});
        if(it==g_notes.end()) return false;
        std::iter_swap(g_notes.begin()+i,it);
    }
    return true;
}

bool SetWorkspaceHidden(bool hidden)
{
    if(GetCapture()) ReleaseCapture();
    if(g_activeEditor) EndInlineEdit(*g_activeEditor);
    HideFormatPanel();
    if(hidden && !RememberNoteOrder()) return false;
    g_hidden=hidden;
    bool ok=true;
    for(auto& n:g_notes) {
        if(hidden) {
            if(!DetachNoteView(*n)) {
                // Keep the entity and hide a failed live view rather than lose data.
                ok=false;
                if(n->hwnd) {
                    PaperPeel::Cancel(n->peel,n->bending);
                    StopBendingTimer(*n);
                    ShowWindow(n->hwnd,SW_HIDE);
                }
                if(n->shadow) ShowWindow(n->shadow,SW_HIDE);
            }
        } else if(n->wantsView) {
            if(!n->hwnd && !AttachNoteView(*n)) {ok=false;continue;}
            if(!n->hwnd || !n->shadow) {ok=false;continue;}
            ShowWindow(n->hwnd,SW_SHOWNOACTIVATE);
            ShowWindow(n->shadow,SW_SHOWNOACTIVATE);
            BringNoteToFront(*n);
        }
    }
    return ok;
}

void ToggleVisibility()
{
    if(!SetWorkspaceHidden(!g_hidden))
        MessageBoxW(nullptr,L"Some note views could not be changed. Note data was retained.",L"PaperMess",MB_OK|MB_ICONWARNING);
}

void ToggleClickThrough()
{
    g_clickThrough = !g_clickThrough;

    if (GetCapture())
        ReleaseCapture();

    HideFormatPanel();

    for (auto& note : g_notes)
    {
        if (!note->hwnd) continue;
        note->dragging = false;
        note->rotating = false;
        note->resizing = false;

        if (g_clickThrough) FinishPeelGesture(*note);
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
// Workspace persistence (bottom-to-top z order)
// --------------------------------------------------
namespace WorkspaceStore {
using namespace PaperPersistence;
inline std::filesystem::path dir;
inline Bytes lastGood;
inline bool enabled=false, repair=false;
constexpr UINT_PTR TIMER=0x6101;
constexpr UINT INTERVAL_MS=2000;
static_assert(PaperFormat::MIN_SIZE==144 && PaperFormat::MAX_SIZE==624);
static_assert(std::size(PaperFormat::FONTS)==6 && COLOR_COUNT==5);
static_assert(MAX_NOTE_LENGTH==MAX_TEXT);
inline Style ToStyle(NoteStyle s){return {uint32_t(s.size),uint32_t(s.face),uint32_t(s.ink)};}
inline NoteStyle FromStyle(const Style& s){return {int(s.size),int(s.face),COLORREF(s.ink)};}
inline bool Capture(Workspace& ws){
    std::vector<Note*> ordered;
    if(!OrderedNotes(ordered)) return false;
    ws.reserve(ordered.size());
    for(auto it=ordered.begin();it!=ordered.end();++it){
        Note& n=**it;if(!SnapshotNoteView(n))return false;
        Record r;
        r.x=int32_t(n.center.x);r.y=int32_t(n.center.y);
        r.width=n.width;r.height=n.height;r.color=n.colorIndex;r.hAlign=n.horizontalAlign;r.vAlign=n.verticalAlign;
        r.base=ToStyle(RichText::Default(n));r.angle=std::remainder(n.angle,2.0*PAPER_PI);
        // A note in flight saves its original resting curvature, never a transient bend.
        r.rest=n.restCurvature;
        r.text.assign(n.text.begin(),n.text.end());
        r.styles.reserve(n.text.size());r.paragraphs.reserve(n.text.size()+1);
        for(size_t i=0;i<n.text.size();++i)r.styles.push_back(ToStyle(RichText::At(n,i)));
        for(size_t i=0;i<=n.text.size();++i)r.paragraphs.push_back(uint32_t(RichText::AlignAt(n,i)));
        ws.push_back(std::move(r));
    }
    return true;
}
inline POINT VisibleCenter(const Record& r){
    POINT p{LONG(r.x),LONG(r.y)};
    if(MonitorFromPoint(p,MONITOR_DEFAULTTONULL))return p;
    HMONITOR monitor=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};mi.cbSize=sizeof(mi);
    if(monitor && GetMonitorInfoW(monitor,&mi)){
        auto clampAxis=[](LONG v,LONG low,LONG high,LONG half){
            if(int64_t(high)-low<=int64_t(half)*2)return LONG((int64_t(low)+high)/2);
            return std::clamp(v,LONG(low+half),LONG(high-half));
        };
        p.x=clampAxis(p.x,mi.rcWork.left,mi.rcWork.right,LONG(r.width/2));
        p.y=clampAxis(p.y,mi.rcWork.top,mi.rcWork.bottom,LONG(r.height/2));
    }
    return p;
}
inline bool Restore(const Workspace& ws){
    for(const auto& r:ws){
        auto n=std::make_unique<Note>();
        n->width=int(r.width);n->height=int(r.height);n->colorIndex=int(r.color);
        n->horizontalAlign=int(r.hAlign);n->verticalAlign=int(r.vAlign);
        n->fontSize=int(r.base.size);n->fontIndex=int(r.base.face);n->inkColor=COLORREF(r.base.ink);
        n->angle=r.angle;n->restCurvature=r.rest;
        n->text.assign(r.text.begin(),r.text.end());n->anchor=n->caret=n->text.size();
        for(auto& s:r.styles)n->richStyles.push_back(FromStyle(s));
        for(auto a:r.paragraphs)n->paragraphStyles.push_back(int(a));
        if(!CreateNoteWindow(std::move(n),VisibleCenter(r)))return false;
        BringNoteToFront(*g_notes.back());
    }
    return true;
}
inline void Start(){
    dir=Directory();std::error_code ec;
    if(!dir.empty())std::filesystem::create_directories(dir,ec);
    if(dir.empty()||ec){MessageBoxW(nullptr,L"Cannot open the workspace folder. Auto-save is disabled for this session.",L"PaperMess",MB_OK|MB_ICONWARNING);CreateNote();return;}
    Workspace ws;Bytes b;
    auto status=Read(dir/L"workspace.pmws",b,ws);
    if(status!=ReadStatus::Valid){
        auto backup=Read(dir/L"workspace.backup.pmws",b,ws);
        if(backup==ReadStatus::Valid){repair=true;MessageBoxW(nullptr,L"The main workspace could not be read. Restoring the last valid backup.",L"PaperMess",MB_OK|MB_ICONWARNING);}
        else if(status==ReadStatus::Missing&&backup==ReadStatus::Missing){enabled=true;CreateNote();return;}
        else{MessageBoxW(nullptr,L"Neither workspace nor backup could be read. Existing files are protected; auto-save is disabled for this session.",L"PaperMess",MB_OK|MB_ICONWARNING);CreateNote();return;}
    }
    lastGood=std::move(b);
    if(!Restore(ws)){
        MessageBoxW(nullptr,L"Workspace restore was incomplete. Auto-save is disabled to protect the original files.",L"PaperMess",MB_OK|MB_ICONWARNING);
        return;
    }
    enabled=true;
}
}

bool SaveWorkspace()
{
    using namespace WorkspaceStore;
    if(!enabled)return true;
    PaperPersistence::Workspace ws;PaperPersistence::Bytes bytes;
    if(!Capture(ws)||!PaperPersistence::Encode(ws,bytes))return false;
    if(!repair && bytes==lastGood)return true;
    // Backup is always a previously validated snapshot, not an unchecked primary file.
    const auto& backup=lastGood.empty()?bytes:lastGood;
    if(!PaperPersistence::AtomicWrite(dir/L"workspace.backup.pmws",backup))return false;
    if(!PaperPersistence::AtomicWrite(dir/L"workspace.pmws",bytes))return false;
    lastGood=std::move(bytes);repair=false;return true;
}
// Exercise the view lifecycle without opening or writing the real workspace.
int RunViewLifecycleTest()
{
    using namespace PaperPersistence;
    std::error_code ec;std::filesystem::create_directories(L"outputs",ec);
    if(ec)return 2;
    std::ofstream out(std::filesystem::path(L"outputs/view_lifecycle_test.csv"),std::ios::trunc);
    if(!out)return 2;
    out<<"cycle,entity_count,detached,old_windows_gone,model_preserved,reattached,snapshot_equal,user_after_detach,gdi_after_detach,status\n";
    g_clickThrough=true;
    auto n=std::make_unique<Note>();
    n->text=L"PaperMess lifecycle \u0e17\u0e14\u0e2a\u0e2d\u0e1a\nSecond line";
    n->width=320;n->height=244;n->colorIndex=2;n->angle=.31;n->restCurvature=.45;
    n->fontSize=16;n->horizontalAlign=1;n->verticalAlign=2;
    RichText::Sync(*n);n->richStyles[0]={23,1,RGB(10,20,30)};
    RECT work{};if(!SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0))return 3;
    if(!CreateNoteWindow(std::move(n),POINT{(work.left+work.right)/2,(work.top+work.bottom)/2}))return 3;
    Note* entity=g_notes.front().get();
    Workspace initial;Bytes expected;
    if(!WorkspaceStore::Capture(initial)||!Encode(initial,expected))return 3;
    bool all=true;
    for(int cycle=1;cycle<=20 && all;++cycle){
        HWND oldNote=entity->hwnd,oldShadow=entity->shadow;
        const NoteData before=static_cast<const NoteData&>(*entity);
        const bool detached=DetachNoteView(*entity);
        const bool gone=detached&&!entity->hwnd&&!entity->shadow&&!IsWindow(oldNote)&&!IsWindow(oldShadow)&&entity->bendingClock==0;
        const bool preserved=g_notes.size()==1&&g_notes.front().get()==entity&&
            entity->text==before.text&&entity->richStyles==before.richStyles&&entity->paragraphStyles==before.paragraphStyles&&
            entity->width==before.width&&entity->height==before.height&&entity->angle==before.angle&&
            entity->restCurvature==before.restCurvature&&entity->center.x==before.center.x&&entity->center.y==before.center.y;
        const auto resources=PaperBenchmark::Sample();
        const bool attached=gone&&AttachNoteView(*entity)&&IsWindow(entity->hwnd)&&IsWindow(entity->shadow);
        Workspace restored;Bytes after;
        const bool equal=attached&&WorkspaceStore::Capture(restored)&&Encode(restored,after)&&after==expected;
        all=detached&&gone&&preserved&&attached&&equal;
        out<<cycle<<','<<g_notes.size()<<','<<detached<<','<<gone<<','<<preserved<<','<<attached<<','<<equal<<','
           <<resources.user<<','<<resources.gdi<<','<<(all?"ok":"failed")<<'\n';out.flush();
        if(!PaperBenchmark::Pump())all=false;
    }
    if(entity->hwnd)DetachNoteView(*entity);
    g_notes.clear();
    return all&&out?0:4;
}

// Synthetic lazy-allocation gate. No production workspace I/O.
int RunLazyResourceTest()
{
    using namespace PaperPersistence;
    using namespace PaperBenchmark;
    std::error_code ec;std::filesystem::create_directories(L"outputs",ec);
    if(ec)return 2;
    std::ofstream out(std::filesystem::path(L"outputs/lazy_resource_test.csv"),std::ios::trunc);
    if(!out)return 2;
    out<<"entities,cycle,phase,attached,shadow_windows,user_handles,gdi_handles,working_mib,private_mib,snapshot_equal,no_detached_timers,status\n";
    g_clickThrough=true;
    RECT work{};if(!SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0))return 3;
    bool all=true;
    for(int count:{100,500}) {
        for(int i=0;i<count;++i){
            auto n=std::make_unique<Note>();
            n->text=L"Synthetic note "+std::to_wstring(i)+L"\nSecond line";
            n->colorIndex=i%COLOR_COUNT;n->angle=(i%5-2)*.06;
            n->center={LONG((int64_t(work.left)+work.right)/2+(i%5)*12),LONG((int64_t(work.top)+work.bottom)/2)};
            n->wantsView=i<5;RichText::Sync(*n);
            g_notes.push_back(std::move(n));
        }
        Workspace initial;Bytes expected;
        if(!WorkspaceStore::Capture(initial)||!Encode(initial,expected))return 3;
        auto row=[&](int cycle,const char* name,int expectedViews,bool operation){
            int views=0,shadows=0;bool timers=true;
            for(const auto& n:g_notes){
                if(n->hwnd&&IsWindow(n->hwnd))++views;
                if(n->shadow&&IsWindow(n->shadow))++shadows;
                if(!n->hwnd&&(n->shadow||n->bendingClock||n->bending.active))timers=false;
            }
            Workspace ws;Bytes bytes;const bool equal=WorkspaceStore::Capture(ws)&&Encode(ws,bytes)&&bytes==expected;
            const auto r=Sample();
            const bool ok=operation&&int(g_notes.size())==count&&views==expectedViews&&shadows==expectedViews&&equal&&timers&&r.valid;
            out<<count<<','<<cycle<<','<<name<<','<<views<<','<<shadows<<','<<r.user<<','<<r.gdi<<','<<r.workingMiB<<','<<r.privateMiB<<','<<equal<<','<<timers<<','<<(ok?"ok":"failed")<<'\n';out.flush();
            return ok&&bool(out);
        };
        all=row(0,"data_only",0,true);
        if(all)all=row(0,"show_five",5,SetWorkspaceHidden(false)&&Wait(200));
        for(int cycle=1;cycle<=3&&all;++cycle){
            all=row(cycle,"hidden",0,SetWorkspaceHidden(true)&&Wait(200));
            if(all)all=row(cycle,"restored",5,SetWorkspaceHidden(false)&&Wait(200));
        }
        if(all)all=row(4,"final_hidden",0,SetWorkspaceHidden(true)&&Wait(200));
        for(auto& n:g_notes)if(n->hwnd)DetachNoteView(*n);
        g_notes.clear();g_hidden=false;
        if(!all)break;
    }
    return all&&out?0:4;
}

// Isolated synthetic workspace. Never calls WorkspaceStore::Start or SaveWorkspace.
int RunPerformanceBaseline()
{
    using namespace PaperBenchmark;
    std::ofstream out;
    if (!Open(out)) return 2;
    g_clickThrough=true; // Prevent clicks on the synthetic test notes.
    auto clear=[](){
        for(auto& n:g_notes)if(IsWindow(n->hwnd))DestroyWindow(n->hwnd);
        g_notes.clear();
    };
    auto phase=[&](int n,const char* name,int active,auto&& work){
        Begin();const auto start=Clock::now();const auto before=Sample();
        const bool ok=work();Row(out,n,name,active,start,before,ok);return ok && bool(out);
    };
    RECT work{};
    if(!SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0))return 3;
    bool ok=phase(0,"initial",0,[&](){return Wait(250);});
    for(int count:{1,10,25,50,100}){
        if(!ok)break;
        ok=phase(count,"create",0,[&](){
            for(int i=0;i<count;++i){
                auto n=std::make_unique<Note>();
                n->colorIndex=i%COLOR_COUNT;
                n->text=L"PaperMess baseline\nTask: Review notes\nSynthetic workspace";
                n->angle=(i%5-2)*.06;
                const LONG w=std::max<LONG>(1,work.right-work.left-320);
                const LONG h=std::max<LONG>(1,work.bottom-work.top-320);
                POINT center{work.left+160+(i*137)%w,work.top+160+(i*83)%h};
                if(!CreateNoteWindow(std::move(n),center)||!Pump())return false;
            }
            return true;
        });
        if(!ok)break;
        if(!Wait(500)){ok=false;break;}
        auto run=[&](int active,double duration){
            std::vector<RECT> positions(active);
            for(int i=0;i<active;++i){if(!GetWindowRect(g_notes[i]->hwnd,&positions[i]))return false;ResetDragMotion(*g_notes[i]);}
            const auto start=Clock::now();double nextMove=0.,nextSave=2000.;
            while(true){
                const double elapsed=Millis(Clock::now()-start);
                if(elapsed>=duration)break;
                if(!Pump())return false;
                if(elapsed>=nextMove && active){
                    nextMove=elapsed+33.;
                    for(int i=0;i<active;++i){
                        auto& n=*g_notes[i];RECT previous{};
                        if(!GetWindowRect(n.hwnd,&previous))return false;
                        int x=positions[i].left+int(std::lround(36.*std::sin(elapsed*.009+i)));
                        int y=positions[i].top+int(std::lround(12.*std::sin(elapsed*.007+i)));
                        if(x==previous.left && y==previous.top)continue;
                        if(!SetWindowPos(n.hwnd,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE))return false;
                        ApplyMovePeel(n,double(x)-previous.left,double(y)-previous.top);
                    }
                }
                if(elapsed>=nextSave){
                    nextSave=elapsed+2000.;
                    Scope timer(Kind::Snapshot);
                    PaperPersistence::Workspace ws;PaperPersistence::Bytes bytes;
                    if(!WorkspaceStore::Capture(ws)||!PaperPersistence::Encode(ws,bytes))return false;
                }
                MsgWaitForMultipleObjectsEx(0,nullptr,5,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            }
            return true;
        };
        ok=phase(count,"idle",0,[&](){return run(0,4000.);});
        if(ok)ok=phase(count,"drag_one",1,[&](){return run(1,5000.);});
        if(ok)ok=phase(count,"settle_one",1,[&](){FinishPeelGesture(*g_notes[0]);return Wait(3000.);});
        const int multi=std::min(count,5);
        if(ok && multi>1)ok=phase(count,"drag_multi",multi,[&](){return run(multi,5000.);});
        if(ok && multi>1)ok=phase(count,"settle_multi",multi,[&](){for(int i=0;i<multi;++i)FinishPeelGesture(*g_notes[i]);return Wait(3000.);});
        const bool completed=ok;
        const bool cleaned=phase(count,"cleanup",0,[&](){clear();return Wait(250.);});
        ok=completed&&cleaned;
    }
    clear();enabled=false;
    if(g_uiFont){DeleteObject(g_uiFont);g_uiFont=nullptr;}
    if(g_panelBrush){DeleteObject(g_panelBrush);g_panelBrush=nullptr;}
    if(g_rotateCursor){DestroyCursor(g_rotateCursor);g_rotateCursor=nullptr;}
    return ok&&out?0:4;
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
    if (message == WM_TIMER && wParam == WorkspaceStore::TIMER) {
        if (!SaveWorkspace()) OutputDebugStringW(L"PaperMess: auto-save failed.\n");
        return 0;
    }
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
                HideFormatPanel();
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
        KillTimer(hwnd,WorkspaceStore::TIMER);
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
    PWSTR commandLine,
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

    const std::wstring args = commandLine ? commandLine : L"";
    const auto first = args.find_first_not_of(L" \t\r\n");
    const auto last = args.find_last_not_of(L" \t\r\n");

    if (first != std::wstring::npos) {
        const auto mode=args.substr(first,last-first+1);
        if (mode==L"--benchmark") return RunPerformanceBaseline();
        if (mode==L"--view-lifecycle-test") return RunViewLifecycleTest();
        if (mode==L"--lazy-resource-test") return RunLazyResourceTest();
    }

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

    WorkspaceStore::Start();
    if (WorkspaceStore::enabled) {
        if (!SaveWorkspace()) OutputDebugStringW(L"PaperMess: initial workspace save failed.\n");
        if (!SetTimer(controller,WorkspaceStore::TIMER,WorkspaceStore::INTERVAL_MS,nullptr))
            MessageBoxW(nullptr,L"Auto-save timer failed. Workspace will still be saved on normal exit.",L"PaperMess",MB_OK|MB_ICONWARNING);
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

    if (!SaveWorkspace())
        MessageBoxW(nullptr,L"Unable to save workspace. The last valid saved version is retained where possible.",L"PaperMess",MB_OK|MB_ICONWARNING);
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

    if (g_rotateCursor) DestroyCursor(g_rotateCursor);

    return result == -1 ? 1 : 0;
}


