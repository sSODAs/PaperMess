#include "app/AppContext.h"
#include "text/RichText.h"
PaperInteraction::Grip GripAt(const Note &note, POINT cursor)
{
    RECT bounds{};
    if (!GetWindowRect(note.hwnd, &bounds))
        return PaperInteraction::Grip::Outside;
    const double dx = cursor.x - (bounds.left + bounds.right - 1) * .5;
    const double dy = cursor.y - (bounds.top + bounds.bottom - 1) * .5;
    const double c = std::cos(note.angle), s = std::sin(note.angle);
    const double x = c * dx + s * dy + (note.width - 1) * .5;
    const double projectedY = -s * dx + c * dy + (note.height - 1) * .5;
    const double y = PaperBending::UnprojectY(projectedY, note.height, MARGIN, note.bending);
    return PaperInteraction::Classify(x, y, note.width, note.height, MARGIN);
}

LPCWSTR GripCursor(PaperInteraction::Grip grip, double angle)
{
    using namespace PaperInteraction;
    if (IsResize(grip))
    {
        switch (CursorAxis(grip, angle))
        {
        case 0:
            return IDC_SIZEWE;
        case 1:
            return IDC_SIZENWSE;
        case 2:
            return IDC_SIZENS;
        default:
            return IDC_SIZENESW;
        }
    }
    return IDC_ARROW;
}

// Monochrome custom rotate cursor: black curved arrow with white outline.

HCURSOR RotateCursor()
{
    if (g_rotateCursor)
        return g_rotateCursor;
    std::array<BYTE, 128> andMask{}, xorMask{};
    andMask.fill(0xff);
    struct P
    {
        double x, y;
    };
    std::array<P, 35> points{};
    constexpr double pi = 3.14159265358979323846;
    for (int i = 0; i <= 32; ++i)
    {
        const double a = (-140.0 + 260.0 * i / 32.0) * pi / 180.0;
        points[i] = {15.5 + 9.0 * std::cos(a), 15.5 + 9.0 * std::sin(a)};
    }
    const P tip = points[32];
    const double a = 120.0 * pi / 180.0;
    const P tangent{-std::sin(a), std::cos(a)};
    const P normal{-tangent.y, tangent.x};
    points[33] = {tip.x - 5.0 * tangent.x + 3.5 * normal.x, tip.y - 5.0 * tangent.y + 3.5 * normal.y};
    points[34] = {tip.x - 5.0 * tangent.x - 3.5 * normal.x, tip.y - 5.0 * tangent.y - 3.5 * normal.y};
    auto distance = [](double x, double y, P u, P v)
    {
        const double dx = v.x - u.x, dy = v.y - u.y;
        const double t = std::clamp(((x - u.x) * dx + (y - u.y) * dy) / (dx * dx + dy * dy), 0., 1.);
        return std::hypot(x - u.x - t * dx, y - u.y - t * dy);
    };
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
        {
            double d = 100.;
            for (int i = 0; i < 32; ++i)
                d = std::min(d, distance(x, y, points[i], points[i + 1]));
            d = std::min(d, distance(x, y, tip, points[33]));
            d = std::min(d, distance(x, y, tip, points[34]));
            if (d <= 2.4)
            {
                const int index = y * 4 + x / 8;
                const BYTE bit = static_cast<BYTE>(0x80u >> (x % 8));
                andMask[index] &= static_cast<BYTE>(~bit);
                if (d > 1.15)
                    xorMask[index] |= bit;
            }
        }
    g_rotateCursor = CreateCursor(g_instance, 16, 16, 32, 32, andMask.data(), xorMask.data());
    return g_rotateCursor ? g_rotateCursor : LoadCursorW(nullptr, IDC_CROSS);
}

void ResetDragMotion(Note &note)
{
    note.dragMotion.Reset();
    note.dragPull = 0.0;
    note.dragClock = NowMicros();
}

void ApplyDragFlex(Note &note, double dx, double dy, ULONGLONG now)
{
    const double elapsed = note.dragClock ? double(now - note.dragClock) * 1e-6 : 1. / 60.;
    note.dragClock = now;
    const double distance = note.dragMotion.Sample(dx, dy, elapsed);
    PaperBending::Impulse(note.bending, distance);
    StartBendingTimer(note);
}

// Ordinary movement is immediate. Adhesion is a visual/physical response,
// never a gate that delays the window following the mouse.
void ApplyMovePeel(Note &note, double dx, double dy, ULONGLONG micros)
{
    const double distance = std::hypot(dx, dy);
    if (distance <= 0.)
        return;
    const double height = note.height - 2.0 * MARGIN;
    note.dragPull = std::min(note.dragPull + distance, PaperPeel::PullThreshold(height));
    if (note.dragPull >= 3.0)
    {
        if (note.peel.stage == PaperPeel::Stage::Reattaching)
            PaperPeel::Cancel(note.peel, note.bending);
        if (note.peel.stage == PaperPeel::Stage::Attached)
            PaperPeel::Begin(note.peel, note.bending);
        if (note.peel.stage == PaperPeel::Stage::Peeling)
        {
            const auto previous = note.bending;
            PaperPeel::Pull(note.peel, note.bending, note.dragPull, height);
            if (previous.angle != note.bending.angle || previous.pinRows != note.bending.pinRows)
                QueueAnimationRender(note);
        }
    }
    ApplyDragFlex(note, dx, dy, micros ? micros : NowMicros());
}

void FinishPeelGesture(Note &note)
{
    if (!PaperPeel::Holding(note.peel))
        return;
    PaperPeel::Release(note.peel, note.bending);
    StartBendingTimer(note);
}

// --------------------------------------------------
void EndInlineEdit(Note &note)
{
    if (!note.editing)
        return;
    note.editing = false;
    note.selectingText = false;
    RichText::ResetCaretIntent(note);
    if (g_formatTarget != &note)
        RichText::Collapse(note);
    if (g_activeEditor == &note)
        g_activeEditor = nullptr;
    if (GetCapture() == note.hwnd)
        ReleaseCapture();
    RenderAndSync(note);
    RequestDesktopLayout();
}

void EditNote(Note &note)
{
    if (g_clickThrough)
        return;
    if (g_activeEditor && g_activeEditor != &note)
        EndInlineEdit(*g_activeEditor);
    BringNoteToFront(note);
    SetForegroundWindow(note.hwnd);
    SetFocus(note.hwnd);
    if (GetFocus() != note.hwnd)
        return;
    if (!note.editing)
    {
        note.anchor = note.caret = note.text.size();
        RichText::ResetCaretIntent(note);
    }
    g_activeEditor = &note;
    note.editing = true;
    RenderAndSync(note);
}

void InsertNoteText(Note &note, const std::wstring &value)
{
    if (value.empty())
        return;
    if (value.size() != 1) RichText::BreakTyping(note);
    RichText::Replace(note, value);
    RenderAndSync(note);
}

void DeleteLastCharacter(Note &note)
{
    RichText::BreakTyping(note);
    RichText::Erase(note, false);
    RenderAndSync(note);
}
void PasteNoteText(Note &note)
{
    if (!OpenClipboard(note.hwnd))
        return;

    std::wstring value;
    HANDLE handle =
        GetClipboardData(CF_UNICODETEXT);

    if (handle)
    {
        const wchar_t *data =
            static_cast<const wchar_t *>(
                GlobalLock(handle));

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

void SetNoteSize(Note &note, int width, int height)
{
    int oldWidth = note.width;
    int oldHeight = note.height;

    note.width = width;
    note.height = height;
    ClampNoteSize(note);
    if (oldWidth == note.width && oldHeight == note.height) return;

    if (!RenderNote(note))
    {
        note.width = oldWidth;
        note.height = oldHeight;
        RenderNote(note);
    }
    else if (oldWidth != note.width || oldHeight != note.height) TouchNote(note);
    note.preferredCaretX.reset();
}

void ResetNoteFormatting(Note &note)
{
    note.fontSize = 16;
    note.fontWeight = 400;
    note.fontDecoration = 0;
    RichText::ResetCaretIntent(note);
    TouchNote(note);
    note.fontIndex = 0;
    note.inkColor = RGB(24, 24, 20);
    note.horizontalAlign = 0;
    note.verticalAlign = 0;
    SetNoteSize(note, DEFAULT_WIDTH, DEFAULT_HEIGHT);
}
