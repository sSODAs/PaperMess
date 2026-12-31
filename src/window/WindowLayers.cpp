#include "app/AppContext.h"
void ApplyModernCorner(HWND hwnd)
{
    const DWORD preference = 2; // DWMWCP_ROUND

    DwmSetWindowAttribute(
        hwnd,
        33, // DWMWA_WINDOW_CORNER_PREFERENCE
        &preference,
        sizeof(preference));
}

inline bool PlaceLayerPair(Note &n, HWND anchor)
{
    if (!IsWindow(n.hwnd) || !IsWindow(n.shadow))
        return false;
    constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    auto topmost = [](HWND h)
    { return (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    if (anchor && (!IsWindow(anchor) || topmost(anchor)))
        return false;
    struct Guard
    {
        Guard() { g_layerPairUpdate = true; }
        ~Guard() { g_layerPairUpdate = false; }
    } guard;
    if (topmost(n.hwnd) && !SetWindowPos(n.hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, flags))
        return false;
    if (topmost(n.shadow) && !SetWindowPos(n.shadow, HWND_NOTOPMOST, 0, 0, 0, 0, flags))
        return false;
    HWND expected = anchor ? GetWindow(anchor, GW_HWNDNEXT) : GetTopWindow(nullptr);
    if (!anchor)
        while (expected && topmost(expected))
            expected = GetWindow(expected, GW_HWNDNEXT);
    const bool noteOK = expected == n.hwnd;
    RECT nr{}, sr{};
    const bool geometry = GetWindowRect(n.hwnd, &nr) && GetWindowRect(n.shadow, &sr) && EqualRect(&nr, &sr);
    const bool shadowOK = GetWindow(n.hwnd, GW_HWNDNEXT) == n.shadow && geometry && IsWindowVisible(n.shadow);
    if (!n.shadowReady)
    {
        if (IsWindowVisible(n.shadow))
            ShowWindow(n.shadow, SW_HIDE);
        return noteOK || SetWindowPos(n.hwnd, anchor ? anchor : HWND_TOP, 0, 0, 0, 0, flags);
    }
    if (noteOK && shadowOK)
        return true;
    if (!GetWindowRect(n.hwnd, &nr))
        return false;
    HDWP batch = BeginDeferWindowPos(2);
    if (batch)
        batch = DeferWindowPos(batch, n.hwnd, anchor ? anchor : HWND_TOP, 0, 0, 0, 0, flags);
    if (batch)
        batch = DeferWindowPos(batch, n.shadow, n.hwnd, nr.left, nr.top, nr.right - nr.left, nr.bottom - nr.top,
                               SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    if (batch && EndDeferWindowPos(batch))
        return true;
    // If batching fails, retry normally; never hide or recreate the note to fix order.
    if (!SetWindowPos(n.hwnd, anchor ? anchor : HWND_TOP, 0, 0, 0, 0, flags))
        return false;
    return SetWindowPos(n.shadow, n.hwnd, nr.left, nr.top, nr.right - nr.left, nr.bottom - nr.top,
                        SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW) != FALSE;
}
namespace DesktopLayers
{
    inline HWND controller = nullptr;
    inline HWINEVENTHOOK foregroundHook = nullptr, minimizeHook = nullptr;
    inline bool queued = false, applying = false;

    inline bool IsHost(HWND h, HWND shell, DWORD shellPid)
    {
        if (h == shell)
            return true;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (!shellPid || pid != shellPid)
            return false;
        wchar_t cls[64]{};
        GetClassNameW(h, cls, 64);
        return lstrcmpW(cls, L"Progman") == 0 ||
               (lstrcmpW(cls, L"WorkerW") == 0 && FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr));
    }
    // A released note can keep bending while another note is clicked.
    // Include it in the same Z-order pass or it can stay topmost above the new selection.
    inline bool Interacting(const Note &n)
    {
        return n.dragging || n.rotating || n.resizing || n.editing;
    }
    void Apply()
    {
        queued = false;
        if (applying || g_hidden)
            return;
        applying = true;
        std::vector<Note *> desktop;
        // Capture actual front-to-back order before changing the Z band.
        for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT))
        {
            for (auto &n : g_notes)
                if (n->hwnd == h && !n->floating && !n->targetWindow && !Interacting(*n) && IsWindowVisible(h))
                {
                    desktop.push_back(n.get());
                    break;
                }
        }
        if (desktop.empty())
        {
            applying = false;
            return;
        }
        const HWND shell = GetShellWindow();
        DWORD shellPid = 0;
        if (shell)
            GetWindowThreadProcessId(shell, &shellPid);
        const DWORD own = GetCurrentProcessId();
        HWND anchor = nullptr;
        bool hostFound = false;
        for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT))
        {
            if (!IsWindowVisible(h) || IsIconic(h))
                continue;
            if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST)
                continue;
            if (IsHost(h, shell, shellPid))
            {
                hostFound = true;
                break;
            }
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid == own)
                continue;
            anchor = h;
        }
        constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        // If Explorer has no recognizable desktop host, only demote to normal windows.
        // Never put a note behind an unknown shell surface or reparent it to Explorer.
        if (!hostFound)
            anchor = nullptr;
        for (auto *n : desktop)
        {
            if (!IsWindow(n->hwnd) || !IsWindow(n->shadow))
                continue;
            if (!PlaceLayerPair(*n, anchor))
                continue;
            anchor = n->shadowReady ? n->shadow : n->hwnd;
        }
        applying = false;
    }
    inline void Request()
    {
        if (controller && !queued && !applying)
        {
            queued = PostMessageW(controller, MESSAGE, 0, 0) != FALSE;
        }
    }
    inline void CALLBACK Event(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) { Request(); }
    void Start(HWND h)
    {
        controller = h;
        foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        minimizeHook = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!foregroundHook || !minimizeHook)
            OutputDebugStringW(L"PaperMess: desktop event hook unavailable; using local events.\n");
        Request();
    }
    void Stop()
    {
        controller = nullptr;
        queued = false;
        if (foregroundHook)
            UnhookWinEvent(foregroundHook);
        if (minimizeHook)
            UnhookWinEvent(minimizeHook);
        foregroundHook = minimizeHook = nullptr;
    }
}
void RequestDesktopLayout() { DesktopLayers::Request(); }
void SetNoteFloating(Note &note, bool floating)
{
    ClearWindowBinding(note);
    note.floating = floating;
    if (!g_hidden && note.wantsView && !note.hwnd && !AttachNoteView(note))
    {
        note.wantsView = false;
        MessageBoxW(nullptr, L"Unable to show note. It remains stored.", L"PaperMess", MB_OK | MB_ICONWARNING);
    }
    if (note.hwnd && floating)
    {
        SetWindowPos(note.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SyncShadow(note);
    }
    RequestDesktopLayout();
    RefreshSidebar();
}

void BringNoteToFront(Note &note)
{
    SetWindowPos(
        note.hwnd,
        HWND_TOPMOST,
        0, 0, 0, 0,
        SWP_NOMOVE |
            SWP_NOSIZE |
            SWP_NOACTIVATE);

    SyncShadow(note);
    RequestDesktopLayout();
}


namespace WindowAttachments
{
    inline HWINEVENTHOOK locationHook = nullptr, objectHook = nullptr, cloakHook = nullptr;
    inline bool applying = false;

    inline bool Matches(const Note &n)
    {
        if (!n.targetWindow || n.targetDestroyed || !IsWindow(n.targetWindow))
            return false;
        DWORD pid = 0;
        const DWORD tid = GetWindowThreadProcessId(n.targetWindow, &pid);
        return pid == n.targetPid && tid == n.targetTid;
    }
    inline bool Cloaked(HWND h)
    {
        DWORD value = 0;
        return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &value, sizeof(value))) && value != 0;
    }
    inline bool Available(HWND h) { return IsWindowVisible(h) && !IsIconic(h) && !Cloaked(h) && !(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST); }
    inline HWND TargetAt(POINT p)
    {
        const DWORD own = GetCurrentProcessId();
        for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT))
        {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (!pid || pid == own || !IsWindowVisible(h) || IsIconic(h) || Cloaked(h))
                continue;
            RECT r{};
            if (!GetWindowRect(h, &r) || !PtInRect(&r, p))
                continue;
            wchar_t cls[80]{};
            GetClassNameW(h, cls, 80);
            if (h == GetShellWindow() || lstrcmpW(cls, L"Progman") == 0 || lstrcmpW(cls, L"WorkerW") == 0 || lstrcmpW(cls, L"Shell_TrayWnd") == 0 || lstrcmpW(cls, L"Shell_SecondaryTrayWnd") == 0)
                return nullptr;
            const auto ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
            // Do not bind behind an overlapping tool/popup or topmost window.
            if ((ex & (WS_EX_TOOLWINDOW | WS_EX_TOPMOST)) || GetWindow(h, GW_OWNER) || GetWindowTextLengthW(h) == 0)
                return nullptr;
            return h;
        }
        return nullptr;
    }
    inline double AxisPosition(double low, double high, double half, double offset, bool farEdge)
    {
        return std::clamp(farEdge ? high - offset : low + offset, low + half, high - half);
    }
    bool PlaceCenter(const Note &n, const RECT &r, POINT &p)
    {
        const double c = std::abs(std::cos(n.angle)), s = std::abs(std::sin(n.angle));
        // Conservative full paper rectangle, independent of transient curvature.
        const double hx = (c * n.width + s * n.height) * .5, hy = (s * n.width + c * n.height) * .5;
        if (double(r.right) - r.left < 2 * hx || double(r.bottom) - r.top < 2 * hy)
            return false;
        p = {LONG(std::lround(AxisPosition(r.left, r.right, hx, n.targetOffsetX, n.targetRight))),
             LONG(std::lround(AxisPosition(r.top, r.bottom, hy, n.targetOffsetY, n.targetBottom)))};
        return true;
    }
    inline bool CreationHostEligible(HWND h)
    {
        if (!h || !IsWindow(h) || !Available(h) || GetAncestor(h,GA_ROOT) != h || GetWindow(h,GW_OWNER)) return false;
        DWORD pid=0; GetWindowThreadProcessId(h,&pid);
        if (!pid || pid == GetCurrentProcessId() || h == GetShellWindow() || GetWindowTextLengthW(h)==0) return false;
        wchar_t cls[80]{}; GetClassNameW(h,cls,80);
        if (lstrcmpW(cls,L"Progman")==0 || lstrcmpW(cls,L"WorkerW")==0 || lstrcmpW(cls,L"Shell_TrayWnd")==0 || lstrcmpW(cls,L"Shell_SecondaryTrayWnd")==0) return false;
        return !(GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW);
    }
    HWND ForegroundHost()
    {
        HWND h=GetForegroundWindow();
        for (const auto &n:g_notes) if(n->hwnd && n->hwnd==h) { h=n->targetWindow; break; }
        if (h && h==g_formatPanel && g_formatTarget) h=g_formatTarget->targetWindow;
        return CreationHostEligible(h)?h:nullptr;
    }
    bool FitCreationCenter(const Note &n, const RECT &r, POINT cursor, POINT &center)
    {
        const LONG hx=n.width/2, hy=n.height/2;
        if (int64_t(r.right)-r.left < 2*hx || int64_t(r.bottom)-r.top < 2*hy) return false;
        if (!PtInRect(&r,cursor)) center={LONG((int64_t(r.left)+r.right)/2),LONG((int64_t(r.top)+r.bottom)/2)};
        center.x=std::clamp(center.x,r.left+hx,r.right-hx);
        center.y=std::clamp(center.y,r.top+hy,r.bottom-hy);
        return true;
    }
    bool BindNewNote(Note &n, HWND h, POINT &center)
    {
        if (!CreationHostEligible(h)) return false;
        RECT r{}; if (!GetWindowRect(h,&r)) return false;
        POINT cursor{}; GetCursorPos(&cursor);
        if(!FitCreationCenter(n,r,cursor,center)) return false;
        DWORD pid=0; const DWORD tid=GetWindowThreadProcessId(h,&pid); if (!pid || !tid) return false;
        n.targetWindow=h; n.targetPid=pid; n.targetTid=tid; n.targetDestroyed=false;
        n.targetRight=center.x>(double(r.left)+r.right)*.5;
        n.targetBottom=center.y>(double(r.top)+r.bottom)*.5;
        n.targetOffsetX=n.targetRight?r.right-center.x:center.x-r.left;
        n.targetOffsetY=n.targetBottom?r.bottom-center.y:center.y-r.top;
        n.floating=false;
        return true;
    }
    void BindAtDrop(Note &n)
    {
        if (n.floating || !n.movedForAttachment)
            return;
        POINT p{};
        if (!GetCursorPos(&p) || SidebarBlocksWindowDrop(p))
            return;
        HWND h = TargetAt(p);
        RECT target{}, noteRect{};
        if (!h || !GetWindowRect(h, &target) || !GetWindowRect(n.hwnd, &noteRect))
        {
            ClearWindowBinding(n);
            return;
        }
        DWORD pid = 0;
        const DWORD tid = GetWindowThreadProcessId(h, &pid);
        if (!pid || !tid)
        {
            ClearWindowBinding(n);
            return;
        }
        const double x = (double(noteRect.left) + noteRect.right) * .5, y = (double(noteRect.top) + noteRect.bottom) * .5;
        n.targetWindow = h;
        n.targetPid = pid;
        n.targetTid = tid;
        n.targetDestroyed = false;
        n.targetRight = x > (double(target.left) + target.right) * .5;
        n.targetBottom = y > (double(target.top) + target.bottom) * .5;
        n.targetOffsetX = n.targetRight ? target.right - x : x - target.left;
        n.targetOffsetY = n.targetBottom ? target.bottom - y : y - target.top;
        n.floating = false;
    }
    // Keep attached notes above their active host even when Windows raises the host on a click.
    // Inactive hosts continue using the normal, host-relative z-order.
    inline bool PlaceActivePair(Note &n, HWND anchor)
    {
        if (!IsWindow(n.hwnd) || !IsWindow(n.shadow))
            return false;
        constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        auto top = [](HWND h)
        { return (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
        if (anchor && (!IsWindow(anchor) || !top(anchor)))
            anchor = nullptr;
        // Suppress intermediate shadow synchronization while changing bands.
        struct Guard
        {
            Guard() { g_layerPairUpdate = true; }
            ~Guard() { g_layerPairUpdate = false; }
        };
        {
            Guard guard;
            if (n.shadowReady && !top(n.shadow) && !SetWindowPos(n.shadow, HWND_TOPMOST, 0, 0, 0, 0, flags))
                return false;
            if (!top(n.hwnd) && !SetWindowPos(n.hwnd, HWND_TOPMOST, 0, 0, 0, 0, flags))
                return false;
            if (anchor && GetWindow(anchor, GW_HWNDNEXT) != n.hwnd)
            {
                if (!SetWindowPos(n.hwnd, anchor, 0, 0, 0, 0, flags))
                    return false;
            }
        }
        SyncShadow(n);
        return true;
    }
    inline bool InGroup(HWND h, HWND target)
    {
        for (const auto &n : g_notes)
            if (n->targetWindow == target && (h == n->hwnd || h == n->shadow))
                return true;
        return false;
    }
    inline void Suspend(Note &n)
    {
        if (!n.hwnd)
            return;
        if (!DetachNoteView(n))
        {
            if (n.hwnd)
                ShowWindow(n.hwnd, SW_HIDE);
            if (n.shadow)
                ShowWindow(n.shadow, SW_HIDE);
        }
    }
    void Apply()
    {
        if (applying)
            return;
        applying = true;
        bool changed = false;
        std::vector<HWND> targets;
        for (auto &ptr : g_notes)
        {
            auto &n = *ptr;
            if (!n.targetWindow)
                continue;
            if (n.dragging)
                continue; // A lifted note can be dropped on a different surface.
            if (!Matches(n))
            {
                Suspend(n);
                if (!n.hwnd && !n.shadow)
                {
                    ClearWindowBinding(n);
                    n.wantsView = false;
                    changed = true;
                }
                continue;
            }
            if (g_hidden || !n.wantsView || !Available(n.targetWindow))
            {
                if (n.hwnd)
                {
                    Suspend(n);
                    changed = true;
                }
                continue;
            }
            RECT r{};
            POINT p{};
            if (!GetWindowRect(n.targetWindow, &r) || !PlaceCenter(n, r, p))
            {
                if (n.hwnd)
                {
                    Suspend(n);
                    changed = true;
                }
                continue;
            }
            if (DesktopLayers::Interacting(n))
                continue;
            if (!n.hwnd)
            {
                n.center = p;
                if (!AttachNoteView(n))
                    continue;
                changed = true;
            }
            if (!n.hwnd || !n.shadow)
                continue;
            if (!IsWindowVisible(n.hwnd))
            {
                ShowWindow(n.hwnd, SW_SHOWNOACTIVATE);
                changed = true;
            }
            RECT bounds{};
            if (!GetWindowRect(n.hwnd, &bounds))
                continue;
            const int x = p.x - (bounds.right - bounds.left) / 2, y = p.y - (bounds.bottom - bounds.top) / 2;
            // Defer host-relative movement during settling, but keep the pair
            // in its host's stacking order even if no other note is stationary.
            if (!n.bendingClock && (bounds.left != x || bounds.top != y))
                SetWindowPos(n.hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            if (std::find(targets.begin(), targets.end(), n.targetWindow) == targets.end())
                targets.push_back(n.targetWindow);
        }
        // Snapshot foreground once for this pass; own note focus belongs to its host.
        HWND activeHost = GetForegroundWindow();
        for (const auto &n : g_notes)
            if (n->hwnd && n->hwnd == activeHost && n->targetWindow)
            {
                activeHost = n->targetWindow;
                break;
            }
        if (g_formatPanel && GetForegroundWindow() == g_formatPanel && g_formatTarget && g_formatTarget->targetWindow)
            activeHost = g_formatTarget->targetWindow;
        // Retire old foreground groups before promoting a new one.
        std::stable_partition(targets.begin(), targets.end(), [&](HWND h)
                              { return h != activeHost; });
        for (HWND target : targets)
        {
            // Normal band only; put each note-shadow pair immediately above its target,
            // not above unrelated foreground windows.
            HWND anchor = GetWindow(target, GW_HWNDPREV);
            while (anchor && InGroup(anchor, target))
                anchor = GetWindow(anchor, GW_HWNDPREV);
            if (anchor && (GetWindowLongPtrW(anchor, GWL_EXSTYLE) & WS_EX_TOPMOST))
                anchor = nullptr;
            std::vector<Note *> group;
            // Preserve current note stacking (front to back).
            for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT))
                for (auto &n : g_notes)
                    if (n->hwnd == h && n->targetWindow == target && IsWindowVisible(h) && !DesktopLayers::Interacting(*n))
                    {
                        group.push_back(n.get());
                        break;
                    }
            if (target == activeHost)
            {
                HWND previous = nullptr;
                for (auto *n : group)
                {
                    if (!PlaceActivePair(*n, previous))
                        continue;
                    previous = n->shadowReady ? n->shadow : n->hwnd;
                }
            }
            else
                for (auto *n : group)
                {
                    if (!PlaceLayerPair(*n, anchor))
                        continue;
                    anchor = n->shadowReady ? n->shadow : n->hwnd;
                }
        }
        applying = false;
        if (changed)
            RefreshSidebar();
    }
    inline void CALLBACK Event(HWINEVENTHOOK, DWORD event, HWND h, LONG object, LONG child, DWORD, DWORD)
    {
        if (!h || object != OBJID_WINDOW || child != 0)
            return;
        bool any = false, match = false;
        for (auto &n : g_notes)
            if (n->targetWindow)
            {
                any = true;
                if (n->targetWindow == h)
                {
                    match = true;
                    if (event == EVENT_OBJECT_DESTROY)
                        n->targetDestroyed = true;
                }
            }
        if (match || (any && event == EVENT_OBJECT_REORDER && GetAncestor(h, GA_ROOT) == h))
            RequestDesktopLayout();
    }
    void Start()
    {
        locationHook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        objectHook = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_REORDER, nullptr, Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        cloakHook = SetWinEventHook(0x8017, 0x8018, nullptr, Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); // CLOAKED / UNCLOAKED
        if (!locationHook || !objectHook || !cloakHook)
            OutputDebugStringW(L"PaperMess: window event hook unavailable; periodic reconciliation remains enabled.\n");
    }
    void Stop()
    {
        if (locationHook)
            UnhookWinEvent(locationHook);
        if (objectHook)
            UnhookWinEvent(objectHook);
        if (cloakHook)
            UnhookWinEvent(cloakHook);
        locationHook = objectHook = cloakHook = nullptr;
    }
} // WindowAttachments
