#include "app/AppContext.h"
#include "ui/ModernPanel.h"
#include "render/NoteRenderer.h"
#include "render/SharedGpuRenderer.h"
#include "workspace/PaperPersistence.h"
#include "image/ImageNoteActions.h"
#include <shellapi.h>

bool IsLiveNote(Note *note)
{
    for (const auto &item : g_notes)
    {
        if (item.get() == note)
            return true;
    }

    return false;
}

// Sampled by the render scheduler once per frame while a resize handle is held.
static void ResizeAt(Note &note, POINT cursor)
{
    double dx =
        cursor.x - note.resizeStart.x;

    double dy =
        cursor.y - note.resizeStart.y;

    double c = std::cos(note.angle);
    double s = std::sin(note.angle);

    double localX = c * dx + s * dy;
    double localY = -s * dx + c * dy;

    const auto delta = PaperInteraction::ResizeDelta(note.resizeGrip, localX, localY);
    const int width = note.resizeStartWidth + static_cast<int>(std::lround(delta.width));
    const int height = note.resizeStartHeight + static_cast<int>(std::lround(delta.height));

    SetNoteSize(note, width, height);

    if (g_formatTarget == &note)
        UpdateFormatPanelFromNote(note);
}

void ApplyResize(Note &note)
{
    POINT cursor{};
    if (GetCursorPos(&cursor))
        ResizeAt(note, cursor);
}

static void SamplePointer(Note &note, LPARAM coords)
{
    POINT screen{GET_X_LPARAM(coords), GET_Y_LPARAM(coords)};
    if (ClientToScreen(note.hwnd, &screen))
        note.pendingMove = NoteView::PointerSample{screen, NowMicros()};
}

void ConsumePointer(Note &view)
{
    if (!view.pendingMove)
        return;
    const auto sample = *view.pendingMove;
    view.pendingMove.reset();
    Note *note = &view;
    const HWND hwnd = note->hwnd;
    if (!hwnd || GetCapture() != hwnd || !IsWindowVisible(hwnd))
        return;
    const POINT cursor = sample.screen;
    if (note->imageEditing)
    {
        const POINT p = cursor;
        PaperImage::MoveImageGesture(*note, p);
        return;
    }
    if (note->selectingText)
    {
        const POINT p = cursor;
        size_t hit = RichText::Hit(*note, p);
        if (hit != note->caret)
        {
            note->caret = hit;
            QueueAnimationRender(*note);
        }
        return;
    }
    if (note->rotating)
    {
        RECT window{};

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
                2.0 * PAPER_PI);

            double delta = std::remainder(
                next - note->angle,
                2.0 * PAPER_PI);

            if (std::abs(delta) > 0.001)
            {
                // One render per frame: mice report far faster than the
                // display refreshes.
                note->angle = next;
                QueueAnimationRender(*note);
            }
        }

        return;
    }

    if (note->dragging)
    {
        RECT previous{};
        GetWindowRect(hwnd, &previous);
        const int x = cursor.x - note->dragOffset.x;
        const int y = cursor.y - note->dragOffset.y;
        if (x == previous.left && y == previous.top)
            return;
        const double dx = double(x) - previous.left;
        const double dy = double(y) - previous.top;

        bool moved = false;
        if (note->movedForAttachment && note->shadow && note->shadowReady && IsWindowVisible(note->shadow))
        {
            // Move note and its shadow in one atomic batch so DWM never
            // composes them at different positions.
            HDWP batch = BeginDeferWindowPos(2);
            const UINT flags = SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER;
            if (batch)
                batch = DeferWindowPos(batch, hwnd, nullptr, x, y, 0, 0, flags);
            if (batch)
                batch = DeferWindowPos(batch, note->shadow, nullptr, x, y, 0, 0, flags);
            if (batch)
            {
                const bool previousPairUpdate = g_layerPairUpdate;
                g_layerPairUpdate = true; // WM_WINDOWPOSCHANGED must not re-sync the shadow.
                moved = EndDeferWindowPos(batch) != FALSE;
                g_layerPairUpdate = previousPairUpdate;
            }
        }
        if (!moved)
            moved = SetWindowPos(hwnd, note->movedForAttachment ? nullptr : HWND_TOPMOST, x, y, 0, 0,
                                 SWP_NOSIZE | SWP_NOACTIVATE | (note->movedForAttachment ? SWP_NOZORDER : 0)) != FALSE;
        if (moved)
        {
            // Check Side Tab contact before expensive paper animation work.
            // A normal move away from the tab never reveals the drawer.
            if (dx != 0.0 || dy != 0.0)
            {
                note->movedForAttachment = true;
                SidebarDragMove(*note, cursor);
            }
            ApplyMovePeel(*note, dx, dy, sample.micros);
        }
    }
}

LRESULT CALLBACK NoteProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    if (message == WM_NCCREATE)
    {
        auto *create =
            reinterpret_cast<CREATESTRUCTW *>(lParam);

        auto *note =
            static_cast<Note *>(create->lpCreateParams);

        SetWindowLongPtrW(
            hwnd,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(note));
    }

    auto *note =
        reinterpret_cast<Note *>(
            GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (!note)
    {
        return DefWindowProcW(
            hwnd, message, wParam, lParam);
    }

    switch (message)
    {
    case WM_SETCURSOR:
    {
        if (LOWORD(lParam) == HTCLIENT)
        {
            POINT cursor{};
            GetCursorPos(&cursor);
            using namespace PaperInteraction;
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            HCURSOR cursorHandle = LoadCursorW(nullptr, IDC_ARROW);
            if (note->imageEditing)
            {
                const auto grip = note->imageGrip == Grip::Outside ? PaperImage::ImageHit(*note, cursor, true) : note->imageGrip;
                cursorHandle = LoadCursorW(nullptr, grip == Grip::Move ? IDC_SIZEALL : GripCursor(grip, note->angle));
            }
            else if (note->editing)
                cursorHandle = LoadCursorW(nullptr, IDC_IBEAM);
            else if (note->resizing)
                cursorHandle = LoadCursorW(nullptr, GripCursor(note->resizeGrip, note->angle));
            else if (note->rotating)
                cursorHandle = RotateCursor();
            else if (note->dragging || PaperPeel::Holding(note->peel))
            { /* normal arrow */
            }
            else if (ctrl && !shift)
                cursorHandle = LoadCursorW(nullptr, GripCursor(GripAt(*note, cursor), note->angle));
            else if (shift && !ctrl)
                cursorHandle = RotateCursor();
            SetCursor(cursorHandle);
            return TRUE;
        }
        break;
    }
    case WM_SHOWWINDOW:
        if (!wParam)
            note->pendingMove.reset();
        break;
    case WM_LBUTTONDOWN:
    {
        note->pendingMove.reset();
        if (note->imageEditing)
        {
            POINT p{};
            GetCursorPos(&p);
            PaperImage::BeginImageGesture(*note, p);
            return 0;
        }
        if (!(wParam & (MK_CONTROL | MK_SHIFT)) &&
            note->text.find_first_of(L"\u2610\u2611") != std::wstring::npos)
        {
            POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            bool box = false;
            if (ClientToScreen(hwnd, &p))
            {
                const auto pos = RichText::Hit(*note, p, &box);
                if (box)
                {
                    if (g_activeEditor && g_activeEditor != note)
                        EndInlineEdit(*g_activeEditor);
                    BringNoteToFront(*note);
                    RichText::CheckBox(*note, pos);
                    RenderAndSync(*note);
                    return 0;
                }
            }
        }
        if (note->editing)
        {
            POINT p{};
            GetCursorPos(&p);
            RichText::ResetCaretIntent(*note);
            RichText::BreakTyping(*note);
            size_t hit = RichText::Hit(*note, p);
            if (!(wParam & MK_SHIFT))
                note->anchor = hit;
            note->caret = hit;
            note->selectingText = true;
            SetCapture(hwnd);
            RenderAndSync(*note);
            return 0;
        }

        if (g_activeEditor)
            EndInlineEdit(*g_activeEditor);

        BringNoteToFront(*note);

        if (PaperPeel::Holding(note->peel))
            return 0;

        // Preserve the original rest-shape shortcut, except during reattachment.
        if ((wParam & (MK_CONTROL | MK_SHIFT)) == (MK_CONTROL | MK_SHIFT))
        {
            if (note->peel.stage == PaperPeel::Stage::Attached)
            {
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
        const Grip grip = GripAt(*note, cursor);
        const bool ctrl = (wParam & MK_CONTROL) != 0;
        const bool shift = (wParam & MK_SHIFT) != 0;
        ResetDragMotion(*note);
        if (ctrl)
        {
            // Ctrl outside the resize edges and corners does nothing.
            if (!IsResize(grip))
                return 0;
            note->resizeGrip = grip;
            note->resizing = true;
            note->dragging = false;
            note->rotating = false;
            note->resizeStart = cursor;
            note->resizeStartWidth = note->width;
            note->resizeStartHeight = note->height;
            StartResizePacing(*note);
            SetCapture(hwnd);
            return 0;
        }

        note->rotating = shift;
        note->dragging = !note->rotating;
        note->movedForAttachment = false;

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
        // Win32 orders the edges. Only motion inside the captured gesture
        // can be replaced. Resize already samples the cursor on this clock.
        if (GetCapture() == hwnd)
        {
            if (note->resizing)
            {
                if (!note->resizeTimerActive)
                    ApplyResize(*note);
            }
            else
            {
                SamplePointer(*note, lParam);
                if (!StartFramePacing())
                    ConsumePointer(*note);
            }
        }
        return 0;

    case WM_LBUTTONUP:
    {
        if (GetCapture() == hwnd && !note->resizing)
        {
            SamplePointer(*note, lParam);
            ConsumePointer(*note);
        }
        if (note->imageEditing)
        {
            PaperImage::FinishImageGesture(*note);
            if (GetCapture() == hwnd)
                ReleaseCapture();
            return 0;
        }
        const bool wasResizing = note->resizing;
        if (note->resizing)
        {
            POINT up{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (ClientToScreen(hwnd, &up))
                ResizeAt(*note, up);
            else
                ApplyResize(*note);
        }
        StopResizePacing(*note);
        const bool storeDrop = note->dragging && SidebarDropCandidate(*note);
        if (note->dragging && !storeDrop)
            WindowAttachments::BindAtDrop(*note);
        note->movedForAttachment = false;
        ResetDragMotion(*note);
        FinishPeelGesture(*note);
        note->selectingText = false;
        note->dragging = false;
        note->rotating = false;
        note->resizing = false;
        if (wasResizing) RenderNote(*note);

        if (GetCapture() == hwnd)
            ReleaseCapture();

        if (storeDrop)
            SidebarStoreDrop(*note);
        else
            SidebarCancelDrag(*note);
        RequestDesktopLayout();
        return 0;
    }

    case WM_LBUTTONDBLCLK:
    {
        if (note->imageEditing)
            return 0;
        if (PaperPeel::Holding(note->peel))
        {
            FinishPeelGesture(*note);
            if (GetCapture() == hwnd)
                ReleaseCapture();
            return 0;
        }
        note->dragging = false;
        note->rotating = false;
        note->resizing = false;

        if (GetCapture() == hwnd)
            ReleaseCapture();

        if (!(wParam & (MK_SHIFT | MK_CONTROL)))
        {
            POINT imagePoint{};
            GetCursorPos(&imagePoint);
            if (PaperImage::ImageHit(*note, imagePoint, false) == PaperImage::Grip::Move)
            {
                PaperImage::BeginImageEdit(*note);
                return 0;
            }
            EditNote(*note);
            if (note->editing)
            {
                POINT p{};
                GetCursorPos(&p);
                note->anchor = note->caret = RichText::Hit(*note, p);
                RenderAndSync(*note);
            }
        }

        return 0;
    }

    case WM_CANCELMODE:
        note->pendingMove.reset();
        StopResizePacing(*note);
        if (note->imageEditing)
        {
            PaperImage::EndImageEdit(*note);
            return 0;
        }
        SidebarCancelDrag(*note);
        note->dragging = note->rotating = note->resizing = false;
        note->selectingText = false;
        ResetDragMotion(*note);
        FinishPeelGesture(*note);
        if (GetCapture() == hwnd)
            ReleaseCapture();
        RequestDesktopLayout();
        return 0;

    case WM_CAPTURECHANGED:
        note->pendingMove.reset();
        StopResizePacing(*note);
        if (note->imageEditing)
        {
            PaperImage::FinishImageGesture(*note);
            return 0;
        }
        SidebarCancelDrag(*note);
        ResetDragMotion(*note);
        FinishPeelGesture(*note);
        note->selectingText = false;
        note->dragging = false;
        note->rotating = false;
        note->resizing = false;
        RequestDesktopLayout();
        return 0;

    case WM_DROPFILES:
    {
        HDROP drop = reinterpret_cast<HDROP>(wParam);
        struct Finish
        {
            HDROP drop;
            ~Finish() { DragFinish(drop); }
        } finish{drop};
        if (g_clickThrough)
            return 0;
        const UINT length = DragQueryFileW(drop, 0, nullptr, 0);
        if (length)
        {
            std::vector<wchar_t> path(length + 1);
            if (DragQueryFileW(drop, 0, path.data(), length + 1))
                PaperImage::AddFile(*note, path.data());
        }
        return 0;
    }
    case WM_KEYDOWN:
    {
        if (note->imageEditing)
        {
            if (wParam == VK_ESCAPE || wParam == VK_RETURN)
                PaperImage::EndImageEdit(*note);
            return 0;
        }
        if (!note->editing)
            break;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (wParam == VK_ESCAPE)
        {
            EndInlineEdit(*note);
            return 0;
        }
        if (ctrl && !alt && (wParam == 'Z' || wParam == 'Y'))
        {
            if (!(lParam & (1LL << 30)))
            {
                const bool redo = wParam == 'Y' || (wParam == 'Z' && shift);
                const bool changed = redo ? RichText::Redo(*note) : RichText::Undo(*note);
                if (changed) RenderAndSync(*note);
            }
            return 0;
        }
        if (ctrl && !alt && (wParam == 'B'  || wParam == 'U' || wParam == 'H' || (shift && wParam == 'L')))
        {
            if (!(lParam & (1LL << 30)))
            {
                if (wParam == 'H')
                    RichText::ToggleHighlight(*note, shift);
                else if (wParam == 'L')
                    RichText::ToggleList(*note);
                else if (wParam == 'B')
                    RichText::ToggleBold(*note);
                else
                    RichText::CycleDecoration(*note);
                RenderAndSync(*note);
            }
            return 0;
        }
        if (wParam == VK_UP || wParam == VK_DOWN)
        {
            RichText::BreakTyping(*note);
            note->typingStyle.reset();
            const size_t next = RichText::VerticalCaret(*note, wParam == VK_UP ? -1 : 1);
            note->caret = next;
            if (!shift)
                note->anchor = next;
            RenderAndSync(*note);
            return 0;
        }
        if (ctrl && !alt && wParam == 'A')
        {
            RichText::ResetCaretIntent(*note);
            note->anchor = 0;
            note->caret = note->text.size();
            RenderAndSync(*note);
            return 0;
        }
        if (ctrl && !alt && wParam == 'V')
        {
            if (!IsClipboardFormatAvailable(CF_UNICODETEXT) && PaperImage::HasClipboardImage())
            {
                if (!(lParam & (1LL << 30)))
                    PaperImage::Paste(*note);
            }
            else
                PasteNoteText(*note);
            return 0;
        }
        if (ctrl && !alt && (wParam == 'C' || wParam == 'X'))
        {
            bool copied = RichText::Copy(*note);
            if (wParam == 'X' && copied)
            {
                RichText::Replace(*note, L"");
                RenderAndSync(*note);
            }
            return 0;
        }
        if (wParam == VK_DELETE)
        {
            RichText::BreakTyping(*note);
            RichText::Erase(*note, true);
            RenderAndSync(*note);
            return 0;
        }
        if (wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_HOME || wParam == VK_END)
        {
            RichText::BreakTyping(*note);
            RichText::ResetCaretIntent(*note);
            auto [a, b] = RichText::Selection(*note);
            size_t next = note->caret;
            if (wParam == VK_LEFT)
                next = !shift && a != b ? a : RichText::Previous(*note, next);
            if (wParam == VK_RIGHT)
                next = !shift && a != b ? b : RichText::Next(*note, next);
            if (wParam == VK_HOME)
            {
                size_t pos = next ? note->text.rfind(L'\n', next - 1) : std::wstring::npos;
                next = pos == std::wstring::npos ? 0 : pos + 1;
            }
            if (wParam == VK_END)
            {
                size_t pos = note->text.find(L'\n', next);
                next = pos == std::wstring::npos ? note->text.size() : pos;
            }
            note->caret = next;
            if (!shift)
                note->anchor = next;
            RenderAndSync(*note);
            return 0;
        }
        return 0;
    }
    case WM_CHAR:
    {
        if (!note->editing)
            return 0;

        // Ctrl combinations must not insert control characters into note text.
        if ((GetKeyState(VK_CONTROL) & 0x8000) && wParam != 8)
            return 0;
        switch (wParam)
        {
        case 8:
            // TranslateMessage also delivers Ctrl+H as a backspace.
            if (!(GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_BACK) & 0x8000))
                DeleteLastCharacter(*note);
            break;

        case 13:
            RichText::BreakTyping(*note);
            RichText::NewLine(*note);
            RenderAndSync(*note);
            break;

        case 9:
            RichText::BreakTyping(*note);
            InsertNoteText(*note, L"    ");
            break;

        default:
            if (wParam >= 32 && wParam != 127)
            {
                InsertNoteText(
                    *note,
                    std::wstring(
                        1,
                        static_cast<wchar_t>(wParam)));
            }
            break;
        }

        return 0;
    }

    case WM_KILLFOCUS:
        if (note->imageEditing)
            PaperImage::EndImageEdit(*note);
        if (note->editing)
            EndInlineEdit(*note);
        RequestDesktopLayout();
        return 0;

    case WM_CONTEXTMENU:
    {
        const POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const bool mouseContext = !(p.x == -1 && p.y == -1);
        const bool imageContext = mouseContext &&
                                  PaperImage::ImageHit(*note, p, note->imageEditing) != PaperImage::Grip::Outside;
        FinishPeelGesture(*note);
        if (imageContext)
        {
            PaperImage::FinishImageGesture(*note);
            if (GetCapture() == hwnd)
                ReleaseCapture();
            if (note->editing)
                EndInlineEdit(*note);
            if (g_formatTarget)
                HideFormatPanel();
            PaperImage::ShowImageContextMenu(*note, p);
        }
        else
        {
            if (note->imageEditing)
                PaperImage::EndImageEdit(*note);
            if (GetCapture() == hwnd)
                ReleaseCapture();
            ShowFormatPanel(*note);
        }
        return 0;
    }

    case WM_QUERYENDSESSION:
        SaveWorkspace();
        return TRUE;
    case WM_ENDSESSION:
        if (wParam)
            SaveWorkspace();
        return 0;
    case WM_CLOSE:
        DeleteNote(note);
        return 0;

    case WM_WINDOWPOSCHANGED:
    {
        RECT bounds{};
        if (GetWindowRect(hwnd, &bounds))
        {
            note->center = {LONG((int64_t(bounds.left) + bounds.right) / 2),
                            LONG((int64_t(bounds.top) + bounds.bottom) / 2)};
        }
        SyncShadow(*note);
    }
    break;

    case WM_NCDESTROY:
        note->pendingMove.reset();
        StopResizePacing(*note);
        g_textureCache.Forget(note);
        SharedGpu::Forget(note);
        SidebarCancelDrag(*note);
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
            0);
        note->hwnd = nullptr;
        break;
    }

    return DefWindowProcW(
        hwnd,
        message,
        wParam,
        lParam);
}

// Note manager

// Synchronize the durable model before releasing its presentation.
bool SnapshotNoteView(Note &note)
{
    if (!note.hwnd)
        return !note.shadow; // NoteData is authoritative while detached.
    if (!IsWindow(note.hwnd))
        return false;
    RECT bounds{};
    if (!GetWindowRect(note.hwnd, &bounds))
        return false;
    note.center = {LONG((int64_t(bounds.left) + bounds.right) / 2),
                   LONG((int64_t(bounds.top) + bounds.bottom) / 2)};
    note.restCurvature = note.peel.stage == PaperPeel::Stage::Attached
                             ? note.bending.rest
                             : note.peel.savedRest;
    return true;
}

bool DetachNoteView(Note &note)
{
    if (!note.hwnd)
        return !note.shadow;
    if (!SnapshotNoteView(note))
        return false;
    if (g_formatTarget == &note)
        HideFormatPanel();
    if (g_activeEditor == &note)
        EndInlineEdit(note);
    if (GetCapture() == note.hwnd)
        ReleaseCapture();
    StopBendingTimer(note);
    HWND hwnd = note.hwnd;
    if (!DestroyWindow(hwnd))
        return false;
    // WM_NCDESTROY owns shadow destruction and clears the HWND.
    if (note.hwnd || note.shadow)
        return false;
    static_cast<NoteView &>(note) = NoteView{};
    return true;
}

bool AttachNoteView(Note &note)
{
    if (note.hwnd || note.shadow)
        return false;
    static_cast<NoteView &>(note) = NoteView{};
    note.anchor = note.caret = note.text.size();
    note.bending.rest = note.restCurvature;
    PaperBending::Snap(note.bending);
    const POINT center = note.center;
    const int canvas = CanvasFor(note);
    note.hwnd = CreateWindowExW(
        ((!_wgetenv(L"PAPERMESS_LEGACY_BACKEND") && SharedGpu::Available()) ? WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED) | WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
            (g_clickThrough ? WS_EX_TRANSPARENT : 0),
        NOTE_CLASS, L"PaperMess Note", WS_POPUP,
        center.x - canvas / 2, center.y - canvas / 2, canvas, canvas,
        nullptr, nullptr, g_instance, &note);
    if (!note.hwnd)
        return false;
    DragAcceptFiles(note.hwnd, TRUE);

    note.shadow = CreateWindowExW(
        WS_EX_LAYERED |
            WS_EX_TOPMOST |
            WS_EX_TOOLWINDOW |
            WS_EX_TRANSPARENT |
            WS_EX_NOACTIVATE,
        NOTE_CLASS,
        L"",
        WS_POPUP,
        center.x - canvas / 2,
        center.y - canvas / 2,
        canvas,
        canvas,
        nullptr,
        nullptr,
        g_instance,
        nullptr);

    if (!note.shadow)
    {
        DestroyWindow(note.hwnd);
        return false;
    }
    // Populate layered surfaces before displaying them, including on restore.
    if (!RenderNote(note))
    {
        DestroyWindow(note.hwnd);
        return false;
    }
    if (!g_hidden)
    {
        ShowWindow(note.hwnd, SW_SHOWNOACTIVATE);
        SyncShadow(note);
    }
    RequestDesktopLayout();
    return true;
}

bool CreateNoteWindow(std::unique_ptr<Note> note, POINT center)
{
    note->center = center;
    g_notes.push_back(std::move(note));
    if (g_hidden || !g_notes.back()->wantsView)
        return true;
    if (!AttachNoteView(*g_notes.back()))
    {
        // Do not destroy the entity while a failed window still references it.
        if (!g_notes.back()->hwnd && !g_notes.back()->shadow)
            g_notes.pop_back();
        MessageBoxW(nullptr, L"Unable to create note view.", L"PaperMess", MB_OK | MB_ICONERROR);
        return false;
    }
    return true;
}

void CreateNote(HWND preferredHost)
{
    if (g_notes.size() >= PaperPersistence::MAX_NOTES)
    {
        MessageBoxW(nullptr, L"Workspace note limit reached.", L"PaperMess", MB_OK | MB_ICONWARNING);
        return;
    }
    auto note = std::make_unique<Note>();
    note->floating = false;
    note->colorIndex = static_cast<int>(g_notes.size() % COLOR_COUNT);
    POINT center{};
    GetCursorPos(&center);
    center.x += 20 + note->width / 2;
    center.y += 20 + note->height / 2;
    TouchNote(*note);
    if (preferredHost)
        WindowAttachments::BindNewNote(*note, preferredHost, center);
    CreateNoteWindow(std::move(note), center);
    RequestDesktopLayout();
    RefreshSidebar();
}

void DeleteNote(Note *note)
{
    auto it = std::find_if(
        g_notes.begin(),
        g_notes.end(),
        [note](const auto &item)
        {
            return item.get() == note;
        });

    if (it == g_notes.end())
        return;

    if (g_activeEditor == note)
        g_activeEditor = nullptr;

    if (g_formatTarget == note)
        HideFormatPanel();

    if (!DetachNoteView(**it))
    {
        OutputDebugStringW(L"PaperMess: unable to detach note; delete canceled.\n");
        return;
    }
    g_notes.erase(it);
    RefreshSidebar();
}

// Global controls

// Preserve detached registry slots; replace live slots with actual bottom-to-top
// window order. Detached entities never participate in Win32 enumeration.
bool OrderedNotes(std::vector<Note *> &ordered)
{
    std::vector<Note *> live;
    size_t expected = 0;
    for (const auto &n : g_notes)
        if (n->hwnd)
            ++expected;
    if (expected)
    {
        for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT))
        {
            auto it = std::find_if(g_notes.begin(), g_notes.end(), [&](const auto &n)
                                   { return n->hwnd == h; });
            if (it != g_notes.end())
                live.push_back(it->get());
        }
        if (live.size() != expected)
            return false;
        std::reverse(live.begin(), live.end());
    }
    ordered.clear();
    ordered.reserve(g_notes.size());
    size_t i = 0;
    for (const auto &n : g_notes)
        ordered.push_back(n->hwnd ? live[i++] : n.get());
    return true;
}

bool RememberNoteOrder()
{
    std::vector<Note *> ordered;
    if (!OrderedNotes(ordered))
        return false;
    for (size_t i = 0; i < ordered.size(); ++i)
    {
        auto it = std::find_if(g_notes.begin() + i, g_notes.end(), [&](const auto &n)
                               { return n.get() == ordered[i]; });
        if (it == g_notes.end())
            return false;
        std::iter_swap(g_notes.begin() + i, it);
    }
    return true;
}

bool SetWorkspaceHidden(bool hidden)
{
    if (GetCapture())
        ReleaseCapture();
    if (g_activeEditor)
        EndInlineEdit(*g_activeEditor);
    HideFormatPanel();
    if (hidden && !RememberNoteOrder())
        return false;
    g_hidden = hidden;
    bool ok = true;
    for (auto &n : g_notes)
    {
        if (hidden)
        {
            if (!DetachNoteView(*n))
            {
                // Keep the entity and hide a failed live view rather than lose data.
                ok = false;
                if (n->hwnd)
                {
                    PaperPeel::Cancel(n->peel, n->bending);
                    StopBendingTimer(*n);
                    ShowWindow(n->hwnd, SW_HIDE);
                }
                if (n->shadow)
                    ShowWindow(n->shadow, SW_HIDE);
            }
        }
        else if (n->wantsView)
        {
            if (n->targetWindow)
                continue; // WindowAttachments restores only when the target is available.
            if (!n->hwnd && !AttachNoteView(*n))
            {
                ok = false;
                continue;
            }
            if (!n->hwnd || !n->shadow)
            {
                ok = false;
                continue;
            }
            ShowWindow(n->hwnd, SW_SHOWNOACTIVATE);
            ShowWindow(n->shadow, SW_SHOWNOACTIVATE);
            BringNoteToFront(*n);
        }
    }
    RequestDesktopLayout();
    return ok;
}

void ToggleVisibility()
{
    if (!SetWorkspaceHidden(!g_hidden))
        MessageBoxW(nullptr, L"Some note views could not be changed. Note data was retained.", L"PaperMess", MB_OK | MB_ICONWARNING);
    RefreshSidebar();
}

void ToggleClickThrough()
{
    g_clickThrough = !g_clickThrough;

    if (GetCapture())
        ReleaseCapture();

    HideFormatPanel();

    for (auto &note : g_notes)
    {
        if (!note->hwnd)
            continue;
        note->dragging = false;
        note->rotating = false;
        note->resizing = false;

        if (g_clickThrough)
        {
            PaperImage::EndImageEdit(*note);
            FinishPeelGesture(*note);
        }
        LONG_PTR style =
            GetWindowLongPtrW(
                note->hwnd,
                GWL_EXSTYLE);

        if (g_clickThrough)
            style |= WS_EX_TRANSPARENT;
        else
            style &= ~WS_EX_TRANSPARENT;

        SetWindowLongPtrW(
            note->hwnd,
            GWL_EXSTYLE,
            style);

        SetWindowPos(
            note->hwnd,
            nullptr,
            0, 0, 0, 0,
            SWP_NOMOVE |
                SWP_NOSIZE |
                SWP_NOZORDER |
                SWP_NOACTIVATE |
                SWP_FRAMECHANGED);
    }
}
