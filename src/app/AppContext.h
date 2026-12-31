#pragma once
// Shared model and cross-module contracts. No implementation include-order dependency.
#include <windows.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "physics/PaperBending.h"
#include "physics/PaperPeel.h"
#include "interaction/PaperInteraction.h"
#include "model/PaperFormat.h"
#include "model/PaperImageTransform.h"
#include "render/PaperRotation.h"
#include "render/PaperRenderCache.h"
inline constexpr int DEFAULT_WIDTH = 280;
inline constexpr int DEFAULT_HEIGHT = 280;
inline constexpr int MARGIN = 12;

inline constexpr int HOTKEY_HIDE = 1;
inline constexpr int HOTKEY_PASS = 2;
inline constexpr int HOTKEY_EXIT = 3;
inline constexpr int HOTKEY_NEW = 4;

inline constexpr wchar_t NOTE_CLASS[] =
    L"PaperMessNote";

inline constexpr wchar_t CONTROLLER_CLASS[] =
    L"PaperMessController";

inline constexpr wchar_t FORMAT_PANEL_CLASS[] =
    L"PaperMessFormatPanel";

// --------------------------------------------------
// Format panel control IDs
// --------------------------------------------------

// --------------------------------------------------
// Paper palette
// --------------------------------------------------

struct PaperColor
{
    const wchar_t *name;
    uint32_t body;
    uint32_t adhesive;
};

inline constexpr PaperColor PALETTE[] = {
    {L"Yellow", 0xFFE1F43B, 0xFFE1F43B},
    {L"Pink", 0xFFFFB5CF, 0xFFFFB5CF},
    {L"Blue", 0xFFB9DDF8, 0xFFB9DDF8},
    {L"Green", 0xFFC4ECA2, 0xFFC4ECA2},
    {L"White", 0xFFF7F5ED, 0xFFF7F5ED}};

inline constexpr int COLOR_COUNT =
    static_cast<int>(std::size(PALETTE));

// --------------------------------------------------
// Note model
// --------------------------------------------------

struct NoteStyle
{
    int size;
    int face;
    COLORREF ink;
    int weight = 400;
    int decoration = 0; // 0 normal, 1 underline, 2 strike
    uint32_t highlight = 0; // none, mint, pink, lavender, yellow, blue
    bool operator==(const NoteStyle &) const = default;
};

namespace PaperImage { struct ImageData; }

// Durable note state: no HWND, renderer or active gesture is required.
struct NoteData
{
    std::wstring title; // optional sidebar name, independent of body text
    std::wstring text;
    std::wstring imageFile; // workspace-relative asset filename, empty for text-only notes
    ImageGeometry::Transform imageTransform;
    bool imageBehindText = false;
    std::vector<NoteStyle> richStyles;
    std::vector<int> paragraphStyles;
    int colorIndex = 0;
    int width = DEFAULT_WIDTH;
    int height = DEFAULT_HEIGHT;
    int fontSize = 16;
    int fontWeight = 400;
    int fontDecoration = 0;
    uint64_t modified = 0; // UTC FILETIME; zero means unknown (legacy workspace)
    int fontIndex = 0;
    COLORREF inkColor = RGB(24, 24, 20);
    int horizontalAlign = 0;
    int verticalAlign = 0;
    POINT center{};
    // Durable folder membership and display intent.
    uint32_t folder = 0;
    bool wantsView = true;
    bool floating = true; // compatibility for synthetic tests; new real notes default to Desktop
    double angle = 0.0;
    double restCurvature = PaperBending::STYLE_TWO; // New notes only; restored notes keep their saved style.
};

// Runtime presentation only. Resetting this must not erase NoteData.
struct NoteView
{
    std::shared_ptr<PaperImage::ImageData> imagePreview;
    unsigned imagePreviewResolution = 0;
    bool imageEditing = false;
    PaperInteraction::Grip imageGrip = PaperInteraction::Grip::Outside;
    ImageGeometry::Rect imageGestureStart;
    ImageGeometry::Point imagePointerStart;
    bool imageGestureChanged = false;
    HWND hwnd = nullptr;
    HWND shadow = nullptr;
    bool shadowReady = false;
    std::optional<PaperRenderCache::ShadowKey<PaperBending::ROWS>> shadowStamp;
    bool editing = false;
    bool previewFrame = false;
    std::optional<float> preferredCaretX;
    std::optional<NoteStyle> typingStyle;
    size_t anchor = 0;
    size_t caret = 0;
    // Editor history is runtime-only and independent for each note.
    struct TextSnapshot {
        std::wstring text;
        std::vector<NoteStyle> styles;
        std::vector<int> paragraphs;
        size_t anchor = 0, caret = 0;
        std::optional<NoteStyle> typingStyle;
        int fontSize = 16, fontWeight = 400, fontDecoration = 0, fontIndex = 0;
        COLORREF inkColor = RGB(24, 24, 20);
        int horizontalAlign = 0, verticalAlign = 0;
        bool imageBehindText = false;
    };
    std::vector<TextSnapshot> undoStack, redoStack;
    ULONGLONG lastTypingMillis = 0;
    bool typingSequence = false;
    bool selectingText = false;
    bool dragging = false;
    bool movedForAttachment = false;
    bool rotating = false;
    bool resizing = false;
    bool resizeTimerActive = false;
    struct PointerSample
    {
        POINT screen;
        ULONGLONG micros;
    };
    std::optional<PointerSample> pendingMove;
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
struct Note : NoteData, NoteView
{
    // Session-only external HWND identity; never serialized or copied with NoteData.
    HWND targetWindow = nullptr;
    DWORD targetPid = 0, targetTid = 0;
    bool targetDestroyed = false, targetRight = false, targetBottom = false;
    double targetOffsetX = 0., targetOffsetY = 0.;
};
inline RECT NoteImageRect(const Note &n)
{
    const int top = n.text.empty() && !n.editing ? MARGIN + 18 : n.height / 2 + 4;
    return {MARGIN + 18, top, n.width - MARGIN - 18, n.height - MARGIN - 18};
}
inline void TouchNote(Note &n)
{
    FILETIME ft{}; GetSystemTimeAsFileTime(&ft);
    n.modified = (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}
inline void ClearWindowBinding(Note &n)
{
    n.targetWindow = nullptr;
    n.targetPid = n.targetTid = 0;
    n.targetDestroyed = false;
}

// Microseconds from the performance counter. GetTickCount64 only advances every
// ~15.6 ms, which is too coarse to time individual animation frames.
inline ULONGLONG NowMicros()
{
    static const ULONGLONG frequency = []
    {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return ULONGLONG(f.QuadPart);
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    const ULONGLONG ticks = ULONGLONG(c.QuadPart);
    return ticks / frequency * 1000000 + ticks % frequency * 1000000 / frequency;
}

inline HINSTANCE g_instance = nullptr;

inline std::vector<std::unique_ptr<Note>> g_notes;
inline std::vector<std::u16string> g_folders{u"Inbox"};
void RefreshSidebar();
void SidebarDragMove(Note &note, POINT cursor);
bool SidebarDropCandidate(Note &note);
void SidebarStoreDrop(Note &note);
void SidebarCancelDrag(Note &note);
void RequestDesktopLayout();
void SetNoteFloating(Note &note, bool floating);
bool AttachNoteView(Note &note);
bool DetachNoteView(Note &note);
bool SidebarBlocksWindowDrop(POINT p);

inline bool g_hidden = false;
inline bool g_clickThrough = false;

inline Note *g_activeEditor = nullptr;
inline Note *g_formatTarget = nullptr;

inline HWND g_formatPanel = nullptr;

inline constexpr size_t MAX_NOTE_LENGTH = 4096;

// --------------------------------------------------
// Forward declarations
// --------------------------------------------------

void CreateNote(HWND preferredHost = nullptr);
bool SaveWorkspace();
bool AutoSaveWorkspace();
void DeleteNote(Note *note);
void EditNote(Note &note);
inline void ShowFormatPanel(Note &note);
void EndInlineEdit(Note &note);
void RenderAndSync(Note &note);

// --------------------------------------------------
// Utility
// --------------------------------------------------

inline bool g_layerPairUpdate = false;
inline HCURSOR g_rotateCursor = nullptr;
bool IsLiveNote(Note *note);
void ApplyModernCorner(HWND hwnd);
int CanvasFor(const Note &note);
void ClampNoteSize(Note &note);
void SyncShadow(Note &note);
bool RenderNote(Note &note);
void StopBendingTimer(Note &note);
void StartBendingTimer(Note &note);
void QueueAnimationRender(Note &note);
void ForgetPendingRender(Note &note);
void ApplyResize(Note &note);
void ConsumePointer(Note &note);
void StartResizePacing(Note &note);
void StopResizePacing(Note &note);
bool StartFramePacing();
bool SidebarSliding();
void SidebarSlideStep();
void ShutdownRenderScheduler();
bool RenderSchedulerRunning();
size_t RenderSchedulerPending();
uint64_t RenderSchedulerFrames();
uint64_t RenderSchedulerCoalesced();
PaperInteraction::Grip GripAt(const Note &note, POINT cursor);
LPCWSTR GripCursor(PaperInteraction::Grip grip, double angle);
HCURSOR RotateCursor();
void ResetDragMotion(Note &note);
void ApplyMovePeel(Note &note, double dx, double dy, ULONGLONG micros = 0);
void FinishPeelGesture(Note &note);
void BringNoteToFront(Note &note);
void InsertNoteText(Note &note, const std::wstring &value);
void DeleteLastCharacter(Note &note);
void PasteNoteText(Note &note);
void SetNoteSize(Note &note, int width, int height);
void ResetNoteFormatting(Note &note);
bool SnapshotNoteView(Note &note);
bool CreateNoteWindow(std::unique_ptr<Note> note, POINT center);
bool OrderedNotes(std::vector<Note *> &ordered);
bool RememberNoteOrder();
bool SetWorkspaceHidden(bool hidden);
void ToggleVisibility();
void ToggleClickThrough();
LRESULT CALLBACK NoteProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
namespace DesktopLayers
{
    inline constexpr UINT MESSAGE = WM_APP + 0x63;
    void Start(HWND h);
    void Stop();
    void Apply();
}
namespace WindowAttachments
{
    void BindAtDrop(Note &n);
    HWND ForegroundHost();
    bool BindNewNote(Note &n, HWND h, POINT &center);
    bool FitCreationCenter(const Note &n, const RECT &r, POINT cursor, POINT &center);
    void Start();
    void Stop();
    void Apply();
    bool PlaceCenter(const Note &n, const RECT &r, POINT &p);
}
namespace Sidebar
{
    bool Start();
    void Stop();
    void FinishNoteName(bool commit);
}
int RunWindowAttachmentTest();
int RunViewLifecycleTest();
int RunLazyResourceTest();
int RunRenderCacheTest();
int RunGpuRenderTest();
int RunSchedulerTest();
int RunInteractionBenchmark();
int RunInteractionPolishTest();
namespace Sidebar { bool TestNoteSorting(); unsigned TestDrawerPolish(); }
int RunPerformanceBaseline(bool cached, const wchar_t *output);