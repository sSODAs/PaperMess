#include <future>
#include "app/AppContext.h"
#include <map>
#include "ui/ModernPanel.h"
#include "workspace/PaperPersistence.h"
// Single owner-drawn drawer; no view resources for stored notes.
namespace Sidebar
{
    using namespace Gdiplus;
    inline HWND hwnd = nullptr, edit = nullptr, renameHost = nullptr;
    // Drawer handle dimensions (pixels at the existing process DPI).
    constexpr int HANDLE = 18;         // Side Tab Width
    constexpr int HANDLE_H = 136;      // Side Tab Height
    constexpr int HANDLE_GRIP_H = 112; // Side Tab Grip Height
    constexpr int HANDLE_PAD = 5;      // Side Tab Grip Padding
    constexpr int BODY_SHIFT = HANDLE - 18, WIDTH = 356 + BODY_SHIFT;
    constexpr ULONGLONG SLIDE_MS = 160;
    inline bool expanded = false, pulling = false, startedOpen = false, autoOpened = false, dropRaised = false;
    inline bool sliding = false, handleMoved = false;
    inline ULONGLONG slideStart = 0;
    inline int slideFrom = HANDLE;
    inline POINT handleStart{};
    inline int reveal = HANDLE, panelH = 580, hover = 0, noteScroll = 0, folderScroll = 0, dropFolder = -1, renameFolder = -1;

    // WM_LBUTTONUP saves a candidate before ReleaseCapture; WM_CAPTURECHANGED
    // cancels the preview, but StoreDrop consumes this saved folder index.
    inline int lastDrop = -1;
    inline unsigned folder = 0;
    inline Note *selected = nullptr;
    inline Note *renamingNote = nullptr;
    inline WNDPROC originalEditProc = nullptr;
    inline HFONT renameFont = nullptr;
    inline Note *rowDrag = nullptr;
    inline Note *incoming = nullptr;
    inline bool compactDrag = false;
    inline void SetCompactDrag(Note &n, bool compact)
    {
        if (compactDrag == compact) return;
        BOOL cloak = compact ? TRUE : FALSE;
        if (n.hwnd && FAILED(DwmSetWindowAttribute(n.hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak)))) return;
        if (n.shadow && FAILED(DwmSetWindowAttribute(n.shadow, DWMWA_CLOAK, &cloak, sizeof(cloak))) && compact)
        {
            BOOL restore = FALSE;
            if (n.hwnd) DwmSetWindowAttribute(n.hwnd, DWMWA_CLOAK, &restore, sizeof(restore));
            return;
        }
        compactDrag = compact;
    }
    inline POINT rowStart{}, dragCursor{};
    inline std::vector<std::pair<int, RECT>> hits;
    inline std::vector<Note *> shownRows;
    inline std::vector<std::u16string> cachedFolders;
    inline std::vector<std::wstring> cachedRows;
    inline std::vector<int> counts;
    constexpr int A_ADD = 2, A_NEW = 3, ROW_BASE = 100, FOLDER_BASE = 1000;
    constexpr int M_SHOW = 3001, M_STORE = 3002, M_DUP = 3004, M_DELETE = 3005, M_NEW = 3010, M_ADD = 3011, M_HIDE = 3012, M_SHOW_ALL = 3013, M_RENAME = 3014, M_DELETE_FOLDER = 3015, M_REFRESH = 3016, M_LAYER = 3017, M_RENAME_NOTE = 3018, M_MOVE_BASE = 3200;
    inline std::wstring Wide(const std::u16string &s) { return {s.begin(), s.end()}; }
    inline unsigned Folder() { return folder < g_folders.size() ? folder : 0u; }
    inline std::wstring FolderLabel(size_t i) { return i == 0 ? L"Unfiled notes" : Wide(g_folders.at(i)); }
    inline void NoteIcon(Graphics &g, int x, int y, DWORD color)
    {
        Pen pen(ModernPanel::C(color), 1.5f);
        pen.SetLineJoin(LineJoinRound);
        Point pts[] = {{x, y}, {x + 13, y}, {x + 19, y + 6}, {x + 19, y + 17}, {x, y + 17}, {x, y}};
        g.DrawLines(&pen, pts, 6);
        g.DrawLine(&pen, x + 13, y, x + 13, y + 6);
        g.DrawLine(&pen, x + 13, y + 6, x + 19, y + 6);
    }
    inline Note *Live(Note *n) { return n && IsLiveNote(n) ? n : nullptr; }
    inline RECT Work()
    {
        RECT r{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &r, 0);
        return r;
    }
    inline void Repaint()
    {
        if (hwnd)
            InvalidateRect(hwnd, nullptr, FALSE);
    }
    inline void Warn() { MessageBoxW(hwnd, L"Operation could not be completed. Note data has been retained.", L"PaperMess", MB_OK | MB_ICONWARNING); }
    inline bool SetVisible(Note &n, bool show)
    {
        if (!show)
        {
            if (!RememberNoteOrder() || !DetachNoteView(n))
                return false;
            ClearWindowBinding(n);
            n.wantsView = false;
            return true;
        }
        if (n.targetWindow)
        {
            n.wantsView = true;
            RequestDesktopLayout();
            return true;
        }
        if (!g_hidden && !n.hwnd && !AttachNoteView(n))
            return false;
        n.wantsView = true;
        if (n.hwnd && !g_hidden)
            BringNoteToFront(n);
        return true;
    }
    inline void AddHit(int id, int x, int y, int w, int h) { hits.push_back({id, {x + BODY_SHIFT, y, x + BODY_SHIFT + w, y + h}}); }
    inline int HitAt(int x, int y)
    {
        POINT p{x, y};
        for (auto i = hits.rbegin(); i != hits.rend(); ++i)
            if (PtInRect(&i->second, p))
                return i->first;
        return 0;
    }
    inline void FolderIcon(Graphics &g, int x, int y, int w, int h, DWORD color)
    {
        Pen p(ModernPanel::C(color), 1.7f);
        p.SetLineJoin(LineJoinRound);
        p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        PointF pts[] = {{float(x), float(y + h)}, {float(x), float(y + 3)}, {float(x + 2), float(y + 1)}, {float(x + w / 3), float(y + 1)}, {float(x + w / 3 + 4), float(y + 6)}, {float(x + w), float(y + 6)}, {float(x + w), float(y + h)}, {float(x), float(y + h)}};
        g.DrawLines(&p, pts, 8);
    }
    inline void Button(Graphics &g, int id, const std::wstring &label, int x, int y, int w, int h, bool primary = false)
    {
        ModernPanel::Round(g, float(x), float(y), float(w), float(h), 8.f, primary ? (hover == id ? 0x444444 : 0x252525) : (hover == id ? 0xF0F0F0 : 0xFFFFFF), primary ? 0x252525 : 0xDEDEDE);
        ModernPanel::Label(g, label, x + 3, y, w - 6, h, 12, primary ? 0xFFFFFF : 0x252525, true);
        AddHit(id, x, y, w, h);
    }
    enum class SortField
    {
        Name,
        Modified,
        Type,
        Size,
        Color
    };
    struct SortSpec
    {
        SortField field = SortField::Name;
        bool descending = false;
    };
    inline std::map<std::u16string, SortSpec> folderSort;
    constexpr UINT M_SORT_NAME = 3400, M_SORT_MODIFIED = 3401, M_SORT_TYPE = 3402, M_SORT_SIZE = 3403, M_SORT_COLOR = 3404, M_SORT_ASC = 3405, M_SORT_DESC = 3406;
    inline SortSpec &SortFor(unsigned f) { return folderSort[g_folders.at(f)]; }
    inline std::wstring Preview(const Note &n)
    {
        if (!n.title.empty())
            return n.title;
        std::wstring p = n.text.substr(0, 90);
        for (auto &c : p)
            if (c < 32)
                c = L' ';
        return p.empty() ? L"Untitled note" : p;
    }
    inline int CompareNote(const Note &a, const Note &b, SortField field)
    {
        auto cmp = [](auto x, auto y)
        { return x < y ? -1 : x > y ? 1
                                    : 0; };
        switch (field)
        {
        case SortField::Modified:
            return cmp(a.modified, b.modified);
        case SortField::Type:
            return cmp(a.targetWindow ? 2 : a.floating ? 1
                                                       : 0,
                       b.targetWindow ? 2 : b.floating ? 1
                                                       : 0);
        case SortField::Size:
            return cmp(a.width * a.height, b.width * b.height);
        case SortField::Color:
            return cmp(a.colorIndex, b.colorIndex);
        default:
        {
            const auto x = Preview(a), y = Preview(b);
            const int result = CompareStringOrdinal(x.c_str(), int(x.size()), y.c_str(), int(y.size()), TRUE);
            return result == CSTR_LESS_THAN ? -1 : result == CSTR_GREATER_THAN ? 1
                                                                               : 0;
        }
        }
    }
    bool TestNoteSorting()
    {
        Note a, b;
        a.title = L"Alpha";
        b.title = L"beta";
        a.modified = 10;
        b.modified = 20;
        a.floating = false;
        b.floating = true;
        a.width = a.height = 144;
        b.width = b.height = 280;
        a.colorIndex = 0;
        b.colorIndex = 4;
        for (auto field : {SortField::Name, SortField::Modified, SortField::Type, SortField::Size, SortField::Color})
        {
            if (CompareNote(a, b, field) >= 0 || CompareNote(b, a, field) <= 0 || CompareNote(a, a, field) != 0)
                return false;
        }
        return true;
    }
    inline void Refresh();
    inline void UpdateSidebarAcrylic(bool force = false);
    constexpr UINT CONTRAST_READY = WM_APP + 71;
    constexpr UINT_PTR CONTRAST_TIMER = 0x504E;
    inline DWORD collapsedGrip = 0xFFFFFF;
    inline std::future<double> contrastSample;
    inline ULONGLONG lastContrastSample = 0;
    inline bool ContrastBusy()
    {
        if (GetCapture() || incoming || pulling || sliding || expanded) return true;
        for (const auto &n : g_notes)
            if (n->dragging || n->rotating || n->resizing || n->bendingClock) return true;
        return false;
    }
    inline double SampleGripContrast(RECT r)
    {
        HDC dc = GetDC(nullptr);
        if (!dc) return -1;
        HDC mem = CreateCompatibleDC(dc);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = 16; bi.bmiHeader.biHeight = -97;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        double result = -1;
        if (mem && bm && bits) {
            auto old = SelectObject(mem, bm);
            if (old && old != HGDI_ERROR) {
                if (BitBlt(mem,0,0,16,97,dc,r.left-19,(r.top+r.bottom)/2-48,SRCCOPY)) {
                    GdiFlush();
                    auto pixels = static_cast<const unsigned char*>(bits);
                    double sum = 0;
                    for (int i=0;i<16*97;++i) sum += .2126*pixels[i*4+2]+.7152*pixels[i*4+1]+.0722*pixels[i*4];
                    result = sum/(16*97);
                }
                SelectObject(mem,old);
            }
        }
        if (bm) DeleteObject(bm);
        if (mem) DeleteDC(mem);
        ReleaseDC(nullptr,dc);
        return result;
    }
    inline void RefreshGripContrast()
    {
        if (!hwnd || ContrastBusy()) return;
        if (contrastSample.valid()) {
            if (contrastSample.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            const double light = contrastSample.get();
            if (light >= 0) {
                const DWORD next = light > 150 ? 0x252525 : light < 110 ? 0xFFFFFF : collapsedGrip;
                if (next != collapsedGrip) { collapsedGrip = next; Repaint(); }
            }
        }
        if (GetTickCount64() - lastContrastSample < 50) return;
        RECT r{};
        if (GetWindowRect(hwnd,&r)) {
            lastContrastSample = GetTickCount64();
            try {
                contrastSample = std::async(std::launch::async, [window = hwnd, r] {
                    const double light = SampleGripContrast(r);
                    PostMessageW(window, CONTRAST_READY, 0, 0);
                    return light;
                });
            }
            catch (...) {} // Contrast is optional; retain last known color.
        }
    }
    // The old title stays in NoteData until a valid non-empty name is committed.
    void FinishNoteName(bool commit)
    {
        if (!renamingNote && renameFolder < 0)
            return;
        Note *n = Live(renamingNote);
        const int f = renameFolder;
        wchar_t buf[PaperPersistence::MAX_TITLE + 1]{};
        if (edit)
            GetWindowTextW(edit, buf, int(std::size(buf)));
        std::wstring name(buf);
        const auto first = name.find_first_not_of(L" \t"), last = name.find_last_not_of(L" \t");
        if (first != std::wstring::npos)
            name = name.substr(first, last - first + 1);
        else
            name.clear();
        renamingNote = nullptr;
        renameFolder = -1; // Clear before hiding EDIT.
        if (commit && !name.empty())
        {
            const std::u16string value(name.begin(), name.end());
            if (n && PaperPersistence::ValidTitle(value))
            {
                if (n->title != name && (!n->title.empty() || Preview(*n) != name))
                {
                    n->title = name;
                    TouchNote(*n);
                }
            }
            else if (f > 0 && size_t(f) < g_folders.size())
            {
                auto proposed = g_folders;
                proposed[f] = value;
                if (PaperPersistence::ValidFolders(proposed))
                {
                    const auto sort = SortFor(unsigned(f));
                    folderSort.erase(g_folders[f]);
                    g_folders = std::move(proposed);
                    folderSort[g_folders[f]] = sort;
                }
            }
        }
        if (edit)
        {
            ShowWindow(edit, SW_HIDE);
            SetWindowTextW(edit, L"");
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), FALSE);
            SendMessageW(edit, EM_SETLIMITTEXT, PaperPersistence::MAX_FOLDER_NAME, 0);
        }
        if (renameHost)
            ShowWindow(renameHost, SW_HIDE);

        Refresh();
        Repaint();
    }
    inline LRESULT CALLBACK RenameEditProc(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        if (renamingNote || renameFolder > 0)
        {
            if (msg == WM_KEYDOWN && w == 'A' && (GetKeyState(VK_CONTROL) & 0x8000))
            {
                SendMessageW(h, EM_SETSEL, 0, -1);
                return 0;
            }
            if (msg == WM_CHAR && w == 1)
                return 0;
            if (msg == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE))
            {
                FinishNoteName(w == VK_RETURN);
                if (hwnd)
                    SetFocus(hwnd);
                return 0;
            }
            if (msg == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE))
                return 0;
            if (msg == WM_KILLFOCUS)
            {
                const LRESULT result = CallWindowProcW(originalEditProc, h, msg, w, l);
                FinishNoteName(true);
                return result;
            }
        }
        return CallWindowProcW(originalEditProc, h, msg, w, l);
    }
    inline void Refresh()
    {
        if (!hwnd || (!expanded && !pulling && !sliding))
            return;
        if (!Live(selected))
            selected = nullptr;
        std::vector<std::wstring> rows;
        std::vector<Note *> pointers;
        std::vector<int> nextCounts(g_folders.size(), 0);
        for (auto &n : g_notes)
        {
            if (n->folder < nextCounts.size())
                ++nextCounts[n->folder];
            if (n->folder != Folder())
                continue;
            pointers.push_back(n.get());
        }
        const auto sort = SortFor(Folder());
        std::stable_sort(pointers.begin(), pointers.end(), [&](Note *a, Note *b)
                         {
            const int c=CompareNote(*a,*b,sort.field);
            return sort.descending?c>0:c<0; });
        // Keep inline editor coordinates stable until the rename is committed.
        if (renamingNote && pointers.size() == shownRows.size() && std::is_permutation(pointers.begin(), pointers.end(), shownRows.begin()))
            pointers = shownRows;
        for (auto *n : pointers)
            rows.push_back(Preview(*n) + L"|" + std::to_wstring(n->colorIndex) + L"|" + (n->wantsView ? (n->hwnd ? L"1" : L"2") : L"0") + (n->targetWindow ? L"W" : n->floating ? L"F"
                                                                                                                                                                                : L"D"));
        if (rows != cachedRows || pointers != shownRows || cachedFolders != g_folders || counts != nextCounts)
        {
            cachedRows = std::move(rows);
            shownRows = std::move(pointers);
            cachedFolders = g_folders;
            counts = std::move(nextCounts);
            Repaint();
        }
    }
    // The drop geometry is independent of WM_PAINT, so a fast mouse-up cannot use stale hit rectangles.
    inline int FolderTop() { return 142; }
    inline int FolderCapacity() { return std::max(1, std::min(5, (panelH - FolderTop() - 156) / 36)); }
    inline int NormalFolderEnd() { return FolderTop() + std::min(int(g_folders.size()) - 1, FolderCapacity()) * 36; }
    inline int MaxFolderScroll() { return std::max(1, int(g_folders.size()) - FolderCapacity()); }
    inline void ClampFolderScroll() { folderScroll = std::clamp(folderScroll, 1, MaxFolderScroll()); }
    // Calculate the paper's actual footprint, rather than its large transparent
    // layered-window canvas. Rotation is accounted for conservatively.
    inline RECT DragPaperBounds(const Note &n)
    {
        RECT r{};
        if (!n.hwnd || !GetWindowRect(n.hwnd, &r))
            return {};
        const LONG cx = LONG((int64_t(r.left) + r.right) / 2);
        const LONG cy = LONG((int64_t(r.top) + r.bottom) / 2);
        const double c = std::abs(std::cos(n.angle)), s = std::abs(std::sin(n.angle));
        const LONG halfW = LONG(std::ceil((c * n.width + s * n.height) / 2.));
        const LONG halfH = LONG(std::ceil((s * n.width + c * n.height) / 2.));
        return {cx - halfW, cy - halfH, cx + halfW, cy + halfH};
    }
    inline bool DragNear(RECT band, POINT cursor, const RECT &paper)
    {
        RECT overlap{};
        return PtInRect(&band, cursor) || IntersectRect(&overlap, &band, &paper);
    }
    inline RECT DrawerHoverBand(const RECT &r)
    {
        return {r.left - 48, r.top - 48, r.right + 8, r.bottom + 48};
    }
    inline RECT GripCollisionBand(const RECT &r)
    {
        // Only the visible Side Tab (plus 2 px for antialiasing), not the full
        // screen edge or the large transparent layered canvas.
        const LONG top = r.top + (r.bottom - r.top - HANDLE_GRIP_H) / 2;
        return {r.left + HANDLE_PAD - 2, top - 2,
                r.left + HANDLE - HANDLE_PAD + 2, top + HANDLE_GRIP_H + 2};
    }
    inline bool PaperTouchesGrip(const Note &n, const RECT &grip)
    {
        RECT bounds{};
        if (!n.hwnd || !GetWindowRect(n.hwnd, &bounds))
            return false;
        // The same projected, curved paper rectangle as PaperMesh::Build.
        // Its shadow and the transparent margin do not trigger the drawer.
        const auto profile = PaperBending::BuildProfile(n.height, MARGIN, n.bending);
        const double top = profile.front().y - (n.height - 1) * .5;
        const double bottom = profile.back().y - (n.height - 1) * .5;
        const double centerY = (top + bottom) * .5;
        const double halfW = (n.width - 2.0 * MARGIN) * .5;
        const double halfH = std::abs(bottom - top) * .5;
        const double c = std::cos(n.angle), s = std::sin(n.angle);
        const double ac = std::abs(c), as = std::abs(s);
        const double px = (double(bounds.left) + bounds.right - 1.) * .5 - s * centerY;
        const double py = (double(bounds.top) + bounds.bottom - 1.) * .5 + c * centerY;
        const double gx = (double(grip.left) + grip.right) * .5;
        const double gy = (double(grip.top) + grip.bottom) * .5;
        const double gw = (grip.right - grip.left) * .5, gh = (grip.bottom - grip.top) * .5;
        const double dx = gx - px, dy = gy - py;
        // Four separating axes of a rotated rectangle and the grip rectangle.
        return std::abs(dx) <= gw + halfW * ac + halfH * as &&
               std::abs(dy) <= gh + halfW * as + halfH * ac &&
               std::abs(c * dx + s * dy) <= halfW + gw * ac + gh * as &&
               std::abs(-s * dx + c * dy) <= halfH + gw * as + gh * ac;
    }

    inline bool GripContact(const Note &n, POINT p, const RECT &drawerRect)
    {
        const RECT grip = GripCollisionBand(drawerRect);
        return PtInRect(&grip, p) || PaperTouchesGrip(n, grip);
    }

    inline RECT FullDrawerBounds()
    {
        const RECT work = Work();
        const LONG top = work.top + std::max<LONG>(0, (work.bottom - work.top - panelH) / 2);
        return {work.right - WIDTH - 3, top, work.right - 3, top + panelH};
    }

    inline int DropTargetClient(POINT p)
    {
        p.x -= BODY_SHIFT;
        // The entire rounded drawer body accepts a drop, but never the grip.
        if (p.x < 18 || p.x >= 356 || p.y < 1 || p.y >= panelH - 1)
            return -1;
        constexpr int radius = 11;
        const int dx = int(p.x) - std::clamp(int(p.x), 18 + radius, 355 - radius);
        const int dy = int(p.y) - std::clamp(int(p.y), 1 + radius, panelH - 2 - radius);
        if (dx * dx + dy * dy > radius * radius)
            return -1;
        // Keep the two create buttons as controls, not drop targets.
        if ((p.x >= 265 && p.x < 341 && p.y >= 22 && p.y < 53) ||
            (p.x >= 309 && p.x < 341 && p.y >= 112 && p.y < 137))
            return -1;
        if (p.x >= 32 && p.x < 341)
        {
            if (p.y >= 76 && p.y < 108)
                return 0;
            const int start = std::clamp(folderScroll, 1, MaxFolderScroll());
            for (int i = start; i < int(g_folders.size()) && i < start + FolderCapacity(); ++i)
            {
                const int y = FolderTop() + (i - start) * 36;
                if (p.y >= y && p.y < y + 32)
                    return i;
            }
        }
        // Background, notes list, row gaps and margins store in the selected folder.
        return int(Folder());
    }

    inline int TargetAt(POINT p)
    {
        if (!hwnd || !incoming || !expanded || pulling || !ScreenToClient(hwnd, &p))
            return -1;
        // During slide-out only the revealed client area accepts a drop.
        RECT visible{};
        if (!GetClientRect(hwnd, &visible) || !PtInRect(&visible, p))
            return -1;
        return DropTargetClient(p);
    }

    inline void UpdateDropHover(POINT p)
    {
        const int target = TargetAt(p);
        if (target != dropFolder)
        {
            dropFolder = target;
            Repaint();
        }
    }

    // Keep the lifted note and its paired shadow above the drawer without
    // changing the note's durable Desktop/Floating/Window attachment state.
    inline bool DragPairAboveDrawer(const Note &n)
    {
        if (!IsWindow(hwnd) || !IsWindow(n.hwnd) ||
            !(GetWindowLongPtrW(n.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST))
            return false;
        if (n.shadowReady && IsWindow(n.shadow) &&
            GetWindow(n.hwnd, GW_HWNDNEXT) != n.shadow)
            return false;
        for (HWND h = GetWindow(hwnd, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV))
            if (h == n.hwnd)
                return true;
        return false;
    }

    inline void EnsureDragPairAboveDrawer(Note &n)
    {
        if (!IsWindow(n.hwnd) || DragPairAboveDrawer(n))
            return;
        if (SetWindowPos(n.hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER))
            SyncShadow(n);
    }

    inline void UpdateSidebarAcrylic(bool force)
    {
        if (!hwnd)
            return;

        const bool showBody = expanded || pulling || sliding;

        static HWND previousWindow = nullptr;
        static bool previousBody = false;

        if (!force &&
            previousWindow == hwnd &&
            previousBody == showBody)
            return;

        if (showBody)
        {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & ~WS_EX_LAYERED);
            AcrylicSurface::Apply(hwnd);
        }
        else
        {
            AcrylicSurface::Clear(hwnd);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED);
            // Per-pixel alpha is supplied by UpdateLayeredWindow in WM_PAINT.
        }
        const DWORD nc = showBody ? 0 : 1;
        const DWORD corners = showBody ? 2 : 1;
        DwmSetWindowAttribute(hwnd, 33, &corners, sizeof(corners));
        const BOOL transitions = showBody ? FALSE : TRUE;
        DwmSetWindowAttribute(hwnd, 3, &transitions, sizeof(transitions));
        DwmSetWindowAttribute(hwnd, 2, &nc, sizeof(nc));
        SetWindowPos(hwnd, nullptr, 0,0,0,0, SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
        if (showBody) KillTimer(hwnd, CONTRAST_TIMER);
        else { SetTimer(hwnd, CONTRAST_TIMER, 50, nullptr); RefreshGripContrast(); }
        previousWindow = hwnd;
        previousBody = showBody;
    }

    inline void Layout()
    {
        if (!hwnd)
            return;

        if (!expanded || pulling || sliding)
            FinishNoteName(true);

        const RECT work = Work();
        panelH = std::max(300, std::min(600, int(work.bottom - work.top) - 24));
        const bool body = expanded || pulling || sliding;
        const int w = (pulling || sliding) ? std::clamp(reveal, HANDLE, WIDTH) : expanded ? WIDTH
                                                                                          : HANDLE;
        const int h = body ? panelH : HANDLE_H;
        const int top = int(work.top) + std::max(0, (int(work.bottom - work.top) - h) / 2);
        const int gripW = HANDLE - 2 * HANDLE_PAD;
        const int gripH = HANDLE_GRIP_H;
        const int gripX = HANDLE_PAD;
        const int gripY = (h - gripH) / 2;

        HRGN r = CreateRoundRectRgn(
            gripX, gripY,
            gripX + gripW,
            gripY + gripH,
            gripW, gripW);

        if (body && w > HANDLE)
        {
            // Intersect the full-size rounded body with the current reveal;
            // its left corner stays stable while the drawer slides.
            HRGN a = CreateRoundRectRgn(HANDLE - 1, 1, WIDTH + 1, h, 22, 22);
            HRGN clip = CreateRectRgn(0, 0, w, h);
            if (a && clip && r)
            {
                CombineRgn(a, a, clip, RGN_AND);
                CombineRgn(r, r, a, RGN_OR);
            }
            if (a)
                DeleteObject(a);
            if (clip)
                DeleteObject(clip);
        }

        if (renameHost && IsWindowVisible(renameHost))
        {
            RECT old{};
            if (!GetWindowRect(hwnd, &old) || old.left != work.right - w - 3 ||
                old.top != top || old.right - old.left != w || old.bottom - old.top != h)
                FinishNoteName(true);
        }

        UpdateSidebarAcrylic();

        if (r && !SetWindowRgn(hwnd, r, FALSE))
            DeleteObject(r);

        SetWindowPos(hwnd, HWND_TOPMOST,
                     work.right - w - 3, top, w, h,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);

        // Opening, collapsing or relayout can raise the drawer again.
        if (incoming && !compactDrag)
            EnsureDragPairAboveDrawer(*incoming);

        if (!pulling && !sliding)
            Refresh();

        Repaint();
    }
    inline bool HandleReleaseTarget(bool wasOpen, bool moved, int dx)
    {
        return !moved ? !wasOpen : (wasOpen ? dx > -45 : dx >= 45);
    }
    inline void BeginSlide(bool open)
    {
        expanded = open;
        slideFrom = reveal;
        slideStart = NowMicros();
        sliding = true;
        if (open)
            Refresh();
        if (!StartFramePacing())
        {
            sliding = false;
            reveal = open ? WIDTH : HANDLE;
        }
        Layout();
    }
    // One frame of the open/close animation, driven by the shared frame clock. A
    // SetTimer(15) here fired anywhere between 0 and 31 ms apart.
    inline void SlideStep()
    {
        if (!hwnd)
        {
            sliding = false;
            return;
        }
        const double t = std::clamp(double(NowMicros() - slideStart) / (double(SLIDE_MS) * 1000.), 0., 1.);
        const double eased = t * t * (3. - 2. * t);
        const int target = expanded ? WIDTH : HANDLE;
        reveal = int(std::lround(slideFrom + (target - slideFrom) * eased));
        if (t >= 1.)
        {
            sliding = false;
            reveal = target;
        }
        Layout();
        if (incoming && expanded)
        {
            RECT bounds{};
            if (GetWindowRect(hwnd, &bounds))
                SetCompactDrag(*incoming, PtInRect(&bounds, dragCursor) != FALSE);
            UpdateDropHover(dragCursor);
        }
        // WM_PAINT is low priority and can starve behind mouse input mid-drag.
        UpdateWindow(hwnd);
    }
    inline void Draw(Graphics &g, int w, int h, bool glass = false)
    {
        ModernPanel::GlassStyleScope style(glass);
        using ModernPanel::C;
        using ModernPanel::Label;
        using ModernPanel::Muted;
        using ModernPanel::Round;
        using ModernPanel::Text;
        using ModernPanel::White;
        hits.clear();

        g.Clear(Color(0,0,0,0));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

        const float gripW = float(HANDLE - 2 * HANDLE_PAD); // Gray bar width
        const float gripH = float(HANDLE_GRIP_H);           // Gray bar height
        const float gripX = float(HANDLE_PAD);
        const float gripY = (h - gripH) * 0.5f;

        Round(g, gripX, gripY, gripW, gripH, gripW * 0.5f,
              (expanded || pulling || sliding) ? (hover == 1 || pulling ? 0x444444 : Text) : collapsedGrip);

        if (!expanded && !pulling && !sliding)
            return;

        g.TranslateTransform(float(BODY_SHIFT), 0.f);
        Round(g, 17, .5f, 356 - 18.f, h - 1.f, 11, glass ? AcrylicSurface::NoFill : White,
              incoming && dropFolder >= 0 ? 0xBBD0B4 : 0);
        Label(g, L"PaperMess", 32, 16, 235, 30, 21, Text, false, true);
        Label(g, L"Workspace", 32, 46, 232, 20, 12, Muted);
        Button(g, A_NEW, L"+ Note", 265, 22, 76, 31, true);
        const bool unfiled = Folder() == 0;
        Round(g, 32, 76, 309, 32, 7, incoming && dropFolder == 0 ? 0xDCECD9 : unfiled            ? 0xE9E9E9
                                                                          : hover == FOLDER_BASE ? 0xF5F5F5
                                                                          : glass                ? AcrylicSurface::NoFill
                                                                                                 : White);
        NoteIcon(g, 44, 83, unfiled ? Text : Muted);
        Label(g, L"Unfiled notes", 75, 76, 217, 32, 13, Text, false, unfiled);
        Label(g, std::to_wstring(counts.empty() ? 0 : counts[0]), 291, 76, 37, 32, 11, Muted, true);
        AddHit(FOLDER_BASE, 32, 76, 309, 32);
        Label(g, L"Folders", 32, 112, 200, 23, 12, Muted);
        Button(g, A_ADD, L"+", 309, 112, 32, 25);

        ClampFolderScroll();
        const int cap = FolderCapacity();
        for (int i = folderScroll; i < int(g_folders.size()) && i < folderScroll + cap; ++i)
        {
            int y = FolderTop() + (i - folderScroll) * 36, id = FOLDER_BASE + i;
            bool active = unsigned(i) == Folder();
            Round(g, 32, float(y), 309, 32, 7, incoming && dropFolder == i ? 0xDCECD9 : active    ? 0xE9E9E9
                                                                                    : hover == id ? 0xF5F5F5
                                                                                    : glass       ? AcrylicSurface::NoFill
                                                                                                  : White);
            FolderIcon(g, 43, y + 7, 20, 16, active ? Text : Muted);
            if (i != renameFolder)
                Label(g, Wide(g_folders[i]), 75, y, 217, 32, 13, Text, false, active);
            Label(g, std::to_wstring(size_t(i) < counts.size() ? counts[i] : 0), 291, y, 37, 32, 11, Muted, true);
            AddHit(id, 32, y, 309, 32);
        }
        const int end = NormalFolderEnd();
        if (int(g_folders.size()) - 1 > cap)
        {
            float track = float(cap * 36 - 4), thumb = std::max(12.f, track * cap / float(g_folders.size() - 1));
            Round(g, 345, float(FolderTop()) + (track - thumb) * (folderScroll - 1) / float(std::max(1, MaxFolderScroll() - 1)), 4, thumb, 2, 0xBBBBBB);
        }

        Label(g, L"Notes  " + std::to_wstring(shownRows.size()), 32, end + 15, 260, 23, 12, Muted);

        const int listTop = end + 42, listBottom = h - 14;
        // Add a Drop Zone before rendering the list of Notes
        if (incoming)
        {
            const bool active = dropFolder == int(Folder());

            const float zoneX = 32.f;
            const float zoneY = float(listTop);
            const float zoneW = 309.f;
            const float zoneH = float(listBottom - listTop);

            Round(g,
                  zoneX, zoneY,
                  zoneW, zoneH,
                  8.f,
                  active ? 0xDCECD9 : 0xF6F8F5,
                  active ? 0xBBD0B4 : 0xDEDEDE);

            Label(g,
                  L"Drop here to store",
                  42, listTop,
                  289, listBottom - listTop,
                  13,
                  active ? 0x45713D : Muted,
                  true);

            g.ResetTransform();
            if (compactDrag && incoming)
            {
                POINT cursor = dragCursor;
                ScreenToClient(hwnd, &cursor);
                const int x = std::clamp(int(cursor.x) + 8, 18, std::max(18, w - 30));
                const int y = std::clamp(int(cursor.y) + 8, 2, std::max(2, h - 30));
                Round(g, float(x), float(y), 24, 26, 4,
                      PALETTE[incoming->colorIndex].body & 0xFFFFFF, 0x999999);
                NoteIcon(g, x + 3, y + 4, 0x555555);
            }
            return;
        }

        const int capacity = std::max(0, (listBottom - listTop) / 74);

        noteScroll = std::clamp(noteScroll, 0, std::max(0, int(shownRows.size()) - capacity));
        for (int i = noteScroll; i < int(shownRows.size()) && i < noteScroll + capacity; ++i)
        {
            Note *n = Live(shownRows[i]);
            if (!n)
                continue;
            int y = listTop + (i - noteScroll) * 74, id = ROW_BASE + i;
            const bool stored = !n->wantsView;
            const bool active = n == selected || hover == id;
            if (stored)
            {
                Round(g, 32, float(y), 309, 64, 8,
                      PALETTE[n->colorIndex].body & 0xFFFFFF);
            }
            else
            {
                if (active)
                    Round(g, 32, float(y), 309, 64, 8, 0xE9E9E9);
                GraphicsPath outline;
                const float top = float(y);
                outline.AddArc(32.f, top, 16.f, 16.f, 180.f, 90.f);
                outline.AddArc(325.f, top, 16.f, 16.f, 270.f, 90.f);
                outline.AddArc(325.f, top + 48.f, 16.f, 16.f, 0.f, 90.f);
                outline.AddArc(32.f, top + 48.f, 16.f, 16.f, 90.f, 90.f);
                outline.CloseFigure();
                Pen dashed(C(active ? 0x777777 : 0xAAAAAA), 1.2f);
                const REAL pattern[] = {5.f, 4.f};
                dashed.SetDashPattern(pattern, 2);
                g.DrawPath(&dashed, &outline);
            }
            if (n != renamingNote)
                Label(g, Preview(*n), 44, y + 8, 285, 18, 13, stored ? Text : 0x888888, false, stored);
            else
            {
                Pen line(C(0x777777), 1.f);
                g.DrawLine(&line, 44, y + 26, 329, y + 26);
            }
            if (stored && n != renamingNote)
            {
                std::wstring snippet = n->text.substr(0, 100);
                for (auto &c : snippet) if (c < 32 || c == RichText::EmptyBox || c == RichText::CheckedBox) c = L' ';
                Label(g, snippet, 44, y + 26, 285, 16, 11, Text);
            }
            Label(g, std::wstring(!n->wantsView ? L"Stored" : n->hwnd ? L"On screen"
                                                                      : L"Hidden") +
                         (n->targetWindow ? L"  |  Window" : n->floating ? L"  |  Floating"
                                                                         : L"  |  Desktop"),
                  44, y + (stored ? 43 : 32), 285, 15, 10, stored ? Text : Muted);
            AddHit(id, 32, y, 309, 64);
        }
        if (shownRows.empty())
            Label(g, Folder() == 0 ? L"No unfiled notes" : L"No notes in this folder", 32, listTop + 12, 309, 38, 13, Muted, true);
        if (capacity > 0 && int(shownRows.size()) > capacity)
        {
            float track = float(std::max(1, listBottom - listTop - 6)), thumb = std::max(12.f, track * capacity / float(shownRows.size()));
            Round(g, 345, float(listTop) + (track - thumb) * noteScroll / float(std::max(1, int(shownRows.size()) - capacity)), 4, thumb, 2, 0xBBBBBB);
        }
        g.ResetTransform();
        (void)w;
    }
    // Native edit uses an independent opaque surface, not the acrylic sidebar.
    inline bool ShowRenameEditor(int x, int y, int width, int height, size_t length)
    {
        if (!IsWindow(renameHost) || !IsWindow(edit))
            return false;
        POINT origin{x, y};
        if (!ClientToScreen(hwnd, &origin))
            return false;
        if (!SetWindowPos(renameHost, HWND_TOPMOST, origin.x, origin.y,
                          width, height, SWP_NOACTIVATE))
            return false;
        if (!MoveWindow(edit, 0, 0, width, height, FALSE))
            return false;
        SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        ShowWindow(edit, SW_SHOW);
        ShowWindow(renameHost, SW_SHOW);
        SetActiveWindow(renameHost);
        SetFocus(edit);
        if (GetFocus() != edit)
            return false;
        SendMessageW(edit, EM_SETSEL, length, length);
        InvalidateRect(edit, nullptr, TRUE);
        UpdateWindow(edit);
        Repaint();
        return true;
    }
    inline void BeginFolderName(int f)
    {
        if (!edit || !originalEditProc || !expanded || pulling || sliding || incoming || f <= 0 || size_t(f) >= g_folders.size())
            return;
        FinishNoteName(true);
        folder = unsigned(f);
        selected = nullptr;
        noteScroll = 0;
        Refresh();
        Repaint();
        UpdateWindow(hwnd);
        const int id = FOLDER_BASE + f;
        auto hit = std::find_if(hits.begin(), hits.end(), [&](const auto &pair)
                                { return pair.first == id; });
        if (hit == hits.end())
            return;
        const int y = int(hit->second.top);
        renameFolder = f;
        SendMessageW(edit, EM_SETLIMITTEXT, PaperPersistence::MAX_FOLDER_NAME, 0);
        if (renameFont)
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(renameFont), FALSE);
        const auto initial = Wide(g_folders[f]);
        SetWindowTextW(edit, initial.c_str());
        if (!ShowRenameEditor(75 + BODY_SHIFT, y + 6, 210, 20, initial.size()))
            FinishNoteName(false);
    }
    inline void BeginNoteName(Note &n)
    {
        if (!edit || !originalEditProc || !expanded || pulling || sliding || incoming)
            return;
        FinishNoteName(true);

        selected = &n;
        Refresh();
        Repaint();
        UpdateWindow(hwnd);
        const auto it = std::find(shownRows.begin(), shownRows.end(), &n);
        if (it == shownRows.end())
            return;
        const int id = ROW_BASE + int(it - shownRows.begin());
        auto hit = std::find_if(hits.begin(), hits.end(), [&](const auto &pair)
                                { return pair.first == id; });
        if (hit == hits.end())
            return;
        const int y = int(hit->second.top);
        renamingNote = &n;
        SendMessageW(edit, EM_SETLIMITTEXT, PaperPersistence::MAX_TITLE, 0);
        if (renameFont)
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(renameFont), FALSE);
        auto initial = Preview(n);
        initial.resize(std::min(initial.size(), size_t(PaperPersistence::MAX_TITLE)));
        SetWindowTextW(edit, initial.c_str());
        if (!ShowRenameEditor(44 + BODY_SHIFT, y + 8, 285, 20, initial.size()))
            FinishNoteName(false);
    }
    inline void AddDefaultFolder()
    {
        renamingNote = nullptr;
        if (g_folders.size() >= PaperPersistence::MAX_FOLDERS)
        {
            Warn();
            return;
        }
        // Find the first unused FolderN, including when a prior folder was renamed.
        for (unsigned i = 1; i <= PaperPersistence::MAX_FOLDERS; ++i)
        {
            const auto name = L"Folder" + std::to_wstring(i);
            const std::u16string value(name.begin(), name.end());
            if (std::find(g_folders.begin(), g_folders.end(), value) != g_folders.end())
                continue;
            g_folders.push_back(value);
            folder = unsigned(g_folders.size() - 1);
            selected = nullptr;
            noteScroll = 0;
            folderScroll = int(folder);
            renameFolder = -1;
            if (edit)
                SetWindowTextW(edit, L"");
            Layout();
            return;
        }
        Warn();
    }
    inline void NewNote(unsigned f)
    {
        if (g_notes.size() >= PaperPersistence::MAX_NOTES)
        {
            Warn();
            return;
        }
        auto n = std::make_unique<Note>();
        n->folder = f;
        TouchNote(*n);
        n->wantsView = false;
        n->floating = false;
        n->colorIndex = int(g_notes.size() % COLOR_COUNT);
        RECT r = Work();
        n->center = {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
        selected = n.get();
        g_notes.push_back(std::move(n));
        folder = f;
        noteScroll = 0;
    }
    inline void Duplicate(Note &n)
    {
        if (g_notes.size() >= PaperPersistence::MAX_NOTES || !SnapshotNoteView(n))
        {
            Warn();
            return;
        }
        auto copy = std::make_unique<Note>();
        static_cast<NoteData &>(*copy) = static_cast<const NoteData &>(n);
        copy->wantsView = false;
        TouchNote(*copy);
        selected = copy.get();
        g_notes.push_back(std::move(copy));
    }
    inline void Group(unsigned f, bool show)
    {
        std::vector<Note *> members;
        for (auto &q : g_notes)
            if (q->folder == f)
                members.push_back(q.get());
        bool ok = true;
        for (auto *n : members)
            if (!SetVisible(*n, show))
                ok = false;
        if (!ok)
            Warn();
    }
    inline void DeleteFolder(unsigned f)
    {
        if (!f || f >= g_folders.size())
            return;
        if (MessageBoxW(hwnd, L"Remove this folder? Its notes will become unfiled, not deleted.", L"PaperMess", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return;
        for (auto &n : g_notes)
        {
            if (n->folder == f)
                n->folder = 0;
            else if (n->folder > f)
                --n->folder;
        }
        g_folders.erase(g_folders.begin() + f);
        folder = 0;
        selected = nullptr;
        noteScroll = folderScroll = 0;
        renameFolder = -1;
        renamingNote = nullptr;
        Layout();
    }
    inline void Action(int id)
    {
        if (id >= FOLDER_BASE && size_t(id - FOLDER_BASE) < g_folders.size())
        {
            folder = unsigned(id - FOLDER_BASE);
            selected = nullptr;
            noteScroll = 0;
        }
        else if (id == A_ADD)
            AddDefaultFolder();
        else if (id == A_NEW)
            NewNote(Folder());
        Refresh();
        Repaint();
    }
    inline void AppendSortMenu(HMENU menu, unsigned f)
    {
        HMENU sub = CreatePopupMenu();
        if (!sub)
            return;
        const auto spec = SortFor(f);
        const wchar_t *names[] = {L"Name", L"Date modified", L"Type", L"Size", L"Color"};
        for (UINT i = 0; i < 5; ++i)
            AppendMenuW(sub, MF_STRING | (int(spec.field) == int(i) ? MF_CHECKED : 0), M_SORT_NAME + i, names[i]);
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sub, MF_STRING | (!spec.descending ? MF_CHECKED : 0), M_SORT_ASC, L"Ascending");
        AppendMenuW(sub, MF_STRING | (spec.descending ? MF_CHECKED : 0), M_SORT_DESC, L"Descending");
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), L"Sort by"))
            DestroyMenu(sub);
    }
    inline void AppendFolderMenu(HMENU menu, int f)
    {
        if (f > 0)
            AppendMenuW(menu, MF_STRING, M_NEW, L"New note in folder");
        AppendMenuW(menu, MF_STRING, M_SHOW_ALL, L"Show all notes");
        AppendMenuW(menu, MF_STRING, M_HIDE, L"Hide all notes");
        AppendSortMenu(menu, unsigned(f));
        if (f > 0)
        {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, M_RENAME, L"Rename folder");
            AppendMenuW(menu, MF_STRING, M_DELETE_FOLDER, L"Delete folder");
        }
    }
    inline void AppendBackgroundMenu(HMENU menu, unsigned target)
    {
        AppendMenuW(menu, MF_STRING, M_NEW, L"New note");
        AppendMenuW(menu, MF_STRING, M_ADD, L"New folder");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendSortMenu(menu, target);
        AppendMenuW(menu, MF_STRING, M_REFRESH, L"Refresh");
    }
    inline void ApplySort(SortSpec &spec, UINT cmd)
    {
        if (cmd >= M_SORT_NAME && cmd <= M_SORT_COLOR)
            spec.field = static_cast<SortField>(cmd - M_SORT_NAME);
        else if (cmd == M_SORT_ASC || cmd == M_SORT_DESC)
            spec.descending = cmd == M_SORT_DESC;
    }
    // Commands remain an HMENU tree; the shared acrylic popup presents it.
    inline void Context(POINT p)
    {
        if (!expanded || pulling || sliding || incoming)
            return;
        POINT client = p;
        if (!ScreenToClient(hwnd, &client))
            return;
        const int hit = HitAt(client.x, client.y);
        Note *n = nullptr;
        int f = -1;
        if (hit >= FOLDER_BASE && size_t(hit - FOLDER_BASE) < g_folders.size())
            f = hit - FOLDER_BASE;
        else if (hit >= ROW_BASE && hit < FOLDER_BASE && size_t(hit - ROW_BASE) < shownRows.size())
            n = Live(shownRows[hit - ROW_BASE]);
        HMENU menu = CreatePopupMenu();
        if (!menu)
            return;
        auto item = [&](UINT id, const wchar_t *label, UINT flags = MF_STRING)
        { AppendMenuW(menu, flags, id, label); };
        if (n)
        {
            selected = n;
            Repaint();
            item(n->wantsView ? M_STORE : M_SHOW, n->wantsView ? L"Store note" : L"Show note");
            HMENU sub = CreatePopupMenu();
            if (sub)
            {
                for (size_t i = 0; i < g_folders.size(); ++i)
                    AppendMenuW(sub, MF_STRING | (i == n->folder ? MF_CHECKED : 0), M_MOVE_BASE + i, FolderLabel(i).c_str());
                if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), L"Move to"))
                    DestroyMenu(sub);
            }
            item(M_LAYER, n->floating || n->targetWindow ? L"Attach to desktop" : L"Float above apps");
            item(M_RENAME_NOTE, L"Rename note");
            item(M_DUP, L"Duplicate");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            item(M_DELETE, L"Delete note");
        }
        else if (f >= 0)
            AppendFolderMenu(menu, f);
        else
            AppendBackgroundMenu(menu, Folder());
        SetForegroundWindow(hwnd);
        const UINT cmd = AcrylicMenu::Track(hwnd, menu, p);
        DestroyMenu(menu);
        n = Live(n);
        const unsigned target = f >= 0 && size_t(f) < g_folders.size() ? unsigned(f) : Folder();
        bool ok = true;
        if (cmd >= M_SORT_NAME && cmd <= M_SORT_DESC && !n)
        {
            ApplySort(SortFor(target), cmd);
            folder = target;
            noteScroll = 0;
        }
        else if (cmd == M_NEW)
            NewNote(target);
        else if (cmd == M_ADD)
            AddDefaultFolder();
        else if (cmd == M_SHOW_ALL)
            Group(target, true);
        else if (cmd == M_HIDE)
            Group(target, false);
        else if (cmd == M_RENAME && f > 0)
            BeginFolderName(f);
        else if (cmd == M_DELETE_FOLDER && f > 0)
            DeleteFolder(target);
        else if (n)
        {
            if (cmd == M_STORE)
                ok = SetVisible(*n, false);
            else if (cmd == M_SHOW)
                ok = SetVisible(*n, true);
            else if (cmd == M_LAYER)
                SetNoteFloating(*n, !n->floating && !n->targetWindow);
            else if (cmd == M_RENAME_NOTE)
                BeginNoteName(*n);
            else if (cmd == M_DUP)
                Duplicate(*n);
            else if (cmd == M_DELETE)
            {
                if (MessageBoxW(hwnd, L"Permanently delete this note?", L"PaperMess", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
                {
                    if (renamingNote == n)
                    {
                        renamingNote = nullptr;
                        renameFolder = -1;
                        Layout();
                    }
                    selected = nullptr;
                    DeleteNote(n);
                }
            }
            else if (cmd >= M_MOVE_BASE && size_t(cmd - M_MOVE_BASE) < g_folders.size())
            {
                n->folder = unsigned(cmd - M_MOVE_BASE);
                selected = nullptr;
            }
        }
        if (!ok)
            Warn();
        Refresh();
        Repaint();
    }
    inline void CancelIncoming()
    {
        if (!incoming)
            return;
        SetCompactDrag(*incoming, false);
        incoming = nullptr;
        dropFolder = -1;
        dropRaised = false;
        ClampFolderScroll();
        if (autoOpened)
        {
            autoOpened = false;
            if (reveal > HANDLE)
            {
                BeginSlide(false);
                return;
            }
            sliding = false;
            expanded = false;
            reveal = HANDLE;
        }
        Layout();
    }
    inline void DragMove(Note &n, POINT p)
    {
        if (!hwnd || pulling)
            return;
        if (incoming != &n)
        {
            if (incoming) CancelIncoming();
            FinishNoteName(true);
            incoming = &n;
            dropFolder = -1;
            lastDrop = -1;
            autoOpened = false;
            dropRaised = false;
        }
        dragCursor = p;
        RECT r{};
        if (!GetWindowRect(hwnd, &r))
            return;
        const RECT paper = DragPaperBounds(n);
        if (!expanded)
        {
            if (!GripContact(n, p, r))
                return; // Ordinary note moves never reveal the drawer.
            // Restore the dragged note's persisted home folder, not the
            // drawer's session-local selection (which starts at Unfiled).
            folder = n.folder < g_folders.size() ? n.folder : 0u;
            selected = &n;
            noteScroll = 0;
            if (folder > 0 && (int(folder) < folderScroll ||
                               int(folder) >= folderScroll + FolderCapacity()))
                folderScroll = int(folder);
            ClampFolderScroll();
            autoOpened = true;
            BeginSlide(true);
            if (!GetWindowRect(hwnd, &r))
                return;
        }
        else if (autoOpened && !DragNear(DrawerHoverBand(FullDrawerBounds()), p, paper))
        {
            // Once the note and cursor leave the destination, retreat smoothly.
            SetCompactDrag(n, false);
            autoOpened = false;
            dropRaised = false;
            dropFolder = -1;
            BeginSlide(false);
            return;
        }
        const bool isNearDrawer = DragNear(DrawerHoverBand(r), p, paper);
        if (isNearDrawer && !dropRaised)
        {
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            dropRaised = true;
        }
        const bool inside = expanded && PtInRect(&r, p);
        SetCompactDrag(n, inside);
        Repaint();
        if (isNearDrawer)
        {
            if (!compactDrag) EnsureDragPairAboveDrawer(n);
        }
        else
            dropRaised = false;
        static ULONGLONG lastScroll = 0;
        const auto now = GetTickCount64();
        if (p.x >= r.left + 32 + BODY_SHIFT && p.x < r.right && now - lastScroll >= 180)
        {
            const int y = p.y - r.top, before = folderScroll;
            if (y >= FolderTop() && y < FolderTop() + 14)
                --folderScroll;
            else if (y >= NormalFolderEnd() - 14 && y < NormalFolderEnd())
                ++folderScroll;
            ClampFolderScroll();
            if (before != folderScroll)
            {
                lastScroll = now;
                Repaint();
            }
        }
        UpdateDropHover(p);
    }
    inline bool DropCandidateAt(Note &n, POINT p)
    {
        // Release position, not the paper's shadow/extent, commits the drop.
        lastDrop = hwnd && incoming == &n ? TargetAt(p) : -1;
        return lastDrop >= 0;
    }
    inline bool DropCandidate(Note &n)
    {
        POINT p{};
        if (!GetCursorPos(&p))
        {
            lastDrop = -1;
            return false;
        }
        return DropCandidateAt(n, p);
    }
    inline void StoreDrop(Note &n)
    {
        const int f = lastDrop;
        lastDrop = -1;
        CancelIncoming();
        if (f < 0 || size_t(f) >= g_folders.size())
            return;
        if (SetVisible(n, false))
        {
            n.folder = unsigned(f);
            folder = unsigned(f);
            selected = &n;
            noteScroll = 0;
            if (f > 0 && (f < folderScroll || f >= folderScroll + FolderCapacity()))
                folderScroll = std::clamp(f, 1, MaxFolderScroll());
        }
        else
            Warn();
        Refresh();
        Repaint();
    }
    inline bool RowDragStarted(POINT start, POINT p)
    {
        return std::hypot(double(p.x - start.x), double(p.y - start.y)) >= 5.;
    }
    inline void Extract(Note &n, POINT p)
    {
        if (g_hidden)
        {
            Warn();
            return;
        }
        const POINT old = n.center;
        const bool wanted = n.wantsView;
        const bool already = n.hwnd != nullptr;
        if (!already)
        {
            n.center = p;
            if (!AttachNoteView(n))
            {
                n.center = old;
                Warn();
                return;
            }
        }
        n.wantsView = true;
        RECT r{};
        if (!GetWindowRect(n.hwnd, &r))
        {
            if (!already)
                DetachNoteView(n);
            n.wantsView = wanted;
            n.center = old;
            Warn();
            return;
        }
        const int x = p.x - (r.right - r.left) / 2, y = p.y - (r.bottom - r.top) / 2;
        if (!SetWindowPos(n.hwnd, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE))
        {
            if (!already)
                DetachNoteView(n);
            n.wantsView = wanted;
            n.center = old;
            Warn();
            return;
        }
        ClearWindowBinding(n);
        n.dragOffset = {p.x - x, p.y - y};
        ResetDragMotion(n);
        n.dragging = true;
        n.movedForAttachment = true;
        n.rotating = n.resizing = false;
        SetCapture(n.hwnd);
        if (GetCapture() != n.hwnd)
            n.dragging = false;
        else
            DragMove(n, p); // Transfer to the real paper immediately, even over the drawer.
        Refresh();
        Repaint();
    }
    inline LRESULT CALLBACK RenameHostProc(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        if (msg == WM_CTLCOLOREDIT && reinterpret_cast<HWND>(l) == edit)
        {
            HDC dc = reinterpret_cast<HDC>(w);
            COLORREF background = RGB(233, 233, 233);
            if (auto *note = Live(renamingNote); note && !note->wantsView)
            {
                const auto body = PALETTE[note->colorIndex].body;
                background = RGB((body >> 16) & 255, (body >> 8) & 255, body & 255);
            }
            SetTextColor(dc, RGB(37, 37, 37));
            SetBkColor(dc, background);
            SetBkMode(dc, OPAQUE);
            SetDCBrushColor(dc, background);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        return DefWindowProcW(h, msg, w, l);
    }
    inline void PaintCollapsedGrip(HWND h)
    {
        RECT r{}; if (!GetWindowRect(h,&r)) return;
        const int w=r.right-r.left, height=r.bottom-r.top;
        if (w<=0 || height<=0) return;
        HDC screen=GetDC(nullptr); if (!screen) return;
        HDC mem=CreateCompatibleDC(screen);
        BITMAPINFO bi{}; bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth=w; bi.bmiHeader.biHeight=-height;
        bi.bmiHeader.biPlanes=1; bi.bmiHeader.biBitCount=32;
        void* bits=nullptr;
        HBITMAP bm=CreateDIBSection(screen,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
        if (mem && bm && bits) {
            auto old=SelectObject(mem,bm);
            if (old && old!=HGDI_ERROR) {
                std::memset(bits,0,size_t(w)*height*4);
                { Bitmap frame(w,height,w*4,PixelFormat32bppPARGB,static_cast<BYTE*>(bits));
                  Graphics g(&frame); Draw(g,w,height,false); g.Flush(FlushIntentionSync); }
                POINT dst{r.left,r.top}, src{}; SIZE size{w,height};
                BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
                UpdateLayeredWindow(h,screen,&dst,&size,mem,&src,0,&blend,ULW_ALPHA);
                SelectObject(mem,old);
            }
        }
        if (bm) DeleteObject(bm); if (mem) DeleteDC(mem); ReleaseDC(nullptr,screen);
    }
    inline LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        switch (msg)
        {
        case WM_CREATE:
            hwnd = h;
            renameHost = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                L"PaperMessRenameHost", L"", WS_POPUP | WS_CLIPCHILDREN,
                0, 0, 0, 0, h, nullptr, g_instance, nullptr);
            if (renameHost)
                edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL,
                    0, 0, 0, 0, renameHost, nullptr, g_instance, nullptr);
            if (edit)
            {
                SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), FALSE);
                SendMessageW(edit, EM_SETLIMITTEXT, PaperPersistence::MAX_FOLDER_NAME, 0);
                originalEditProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(RenameEditProc)));
                renameFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(h, &ps);

            RECT r{};
            GetClientRect(h, &r);

            if (!expanded && !pulling && !sliding) PaintCollapsedGrip(h);
            else if (r.right > 0 && r.bottom > 0)
            {
                const bool glass = AcrylicSurface::Active(h);

                AcrylicSurface::Paint(
                    dc, r.right, r.bottom,
                    [&](Graphics &buffer)
                    {
                        Draw(buffer, r.right, r.bottom, glass);
                    });
            }

            EndPaint(h, &ps);
            return 0;
        }

        case WM_DWMCOMPOSITIONCHANGED:
        case WM_SETTINGCHANGE:
            UpdateSidebarAcrylic(true);
            Repaint();
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT)
            {
                POINT p{};
                GetCursorPos(&p);
                ScreenToClient(h, &p);
                SetCursor(LoadCursorW(nullptr, pulling ? IDC_SIZEWE : p.x < HANDLE ? IDC_HAND
                                                                                   : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN:
        {
            FinishNoteName(true);
            POINT p{};
            GetCursorPos(&p);
            const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
            if (incoming || sliding)
                return 0;
            if (!expanded || x < HANDLE)
            {
                pulling = true;
                startedOpen = expanded;
                handleStart = p;
                handleMoved = false;
                reveal = expanded ? WIDTH : HANDLE;
                Refresh();
                SetCapture(h);
                return 0;
            }
            const int id = HitAt(x, y);
            if (id >= ROW_BASE && id < FOLDER_BASE)
            {
                const int i = id - ROW_BASE;
                if (i < int(shownRows.size()) && Live(shownRows[i]))
                {
                    selected = rowDrag = shownRows[i];
                    rowStart = p;
                    SetCapture(h);
                    Repaint();
                }
            }
            else
                Action(id);
            return 0;
        }
        case WM_LBUTTONDBLCLK:
        {
            if (!expanded || pulling || sliding || incoming || GET_X_LPARAM(l) < HANDLE)
                return 0;
            const int id = HitAt(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            rowDrag = nullptr;
            if (GetCapture() == h)
                ReleaseCapture();
            if (id > FOLDER_BASE && size_t(id - FOLDER_BASE) < g_folders.size())
                BeginFolderName(id - FOLDER_BASE);
            else if (id >= ROW_BASE && id < FOLDER_BASE &&
                     size_t(id - ROW_BASE) < shownRows.size())
            {
                if (Note *n = Live(shownRows[id - ROW_BASE]))
                    BeginNoteName(*n);
            }
            return 0;
        }
        case WM_CONTEXTMENU:
        {
            FinishNoteName(true);
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (p.x == -1 && p.y == -1)
                GetCursorPos(&p);
            Context(p);
            return 0;
        }
        case WM_MOUSEMOVE:
        {
            POINT p{};
            GetCursorPos(&p);
            if (pulling)
            {
                const int dx = int(handleStart.x - p.x);
                handleMoved = handleMoved || std::abs(dx) >= 6 || std::abs(int(handleStart.y - p.y)) >= 6;
                int next = std::clamp((startedOpen ? WIDTH : HANDLE) + dx, HANDLE, WIDTH);
                if (next != reveal)
                {
                    reveal = next;
                    Layout();
                }
                return 0;
            }
            if (rowDrag)
            {
                if (RowDragStarted(rowStart, p))
                {
                    Note *n = Live(rowDrag);
                    rowDrag = nullptr;
                    if (n)
                        Extract(*n, p);
                    if (GetCapture() == h)
                        ReleaseCapture();
                }
                return 0;
            }
            const int next = !expanded || GET_X_LPARAM(l) < HANDLE ? 1 : HitAt(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            if (next != hover)
            {
                hover = next;
                Repaint();
            }
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (!pulling)
            {
                hover = 0;
                Repaint();
            }
            return 0;
        case WM_LBUTTONUP:
            if (pulling)
            {
                POINT p{};
                GetCursorPos(&p);
                const int dx = int(handleStart.x - p.x);
                const bool moved = handleMoved || std::abs(dx) >= 6 || std::abs(int(handleStart.y - p.y)) >= 6;
                const bool target = HandleReleaseTarget(startedOpen, moved, dx);
                pulling = false;
                if (!target)
                {
                    renameFolder = -1;
                    renamingNote = nullptr;
                }
                if (reveal == (target ? WIDTH : HANDLE))
                {
                    expanded = target;
                    Layout();
                }
                else
                    BeginSlide(target);
            }
            rowDrag = nullptr;
            if (GetCapture() == h)
                ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            if (pulling)
            {
                pulling = false;
                expanded = startedOpen;
                reveal = expanded ? WIDTH : HANDLE;
                Layout();
            }
            rowDrag = nullptr;
            return 0;
        case WM_CANCELMODE:
            if (GetCapture() == h)
                ReleaseCapture();
            return 0;
        case CONTRAST_READY:
            // Fall back to the sampling timer if the future is not ready yet.
            RefreshGripContrast();
            return 0;
        case WM_TIMER:
            if (w == CONTRAST_TIMER) { RefreshGripContrast(); return 0; }
            break;
        case WM_MOUSEWHEEL:
            if (expanded && !sliding)
            {
                FinishNoteName(true);
                int d = GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1;
                POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                ScreenToClient(h, &p);
                if (p.y < NormalFolderEnd() + 8)
                {
                    folderScroll += d;
                    ClampFolderScroll();
                }
                else
                    noteScroll += d;
                Repaint();
            }
            return 0;
        case WM_KEYDOWN:
            if (w == VK_ESCAPE)
            {
                if (GetCapture() == h)
                    ReleaseCapture();
                FinishNoteName(false);
                Layout();
                return 0;
            }
            break;
        case WM_CLOSE:
            FinishNoteName(true);
            sliding = false;
            expanded = false;
            pulling = false;
            renameFolder = -1;
            renamingNote = nullptr;
            reveal = HANDLE;
            Layout();
            return 0;
        case WM_DISPLAYCHANGE:
            Layout();
            return 0;
        case WM_DESTROY:
            if (incoming) SetCompactDrag(*incoming, false);
            compactDrag = false;
            AcrylicSurface::Clear(h);
            sliding = false;
            if (renameFont)
            {
                DeleteObject(renameFont);
                renameFont = nullptr;
            }
            if (IsWindow(renameHost))
                DestroyWindow(renameHost);
            hwnd = edit = renameHost = nullptr;
            originalEditProc = nullptr;
            selected = rowDrag = incoming = renamingNote = nullptr;
            shownRows.clear();
            cachedRows.clear();
            cachedFolders.clear();
            counts.clear();
            return 0;
        }
        return DefWindowProcW(h, msg, w, l);
    }
    inline ULONG_PTR token = 0;
    bool Start()
    {
        GdiplusStartupInput input;
        if (GdiplusStartup(&token, &input, nullptr) != Ok)
            return false;
        WNDCLASSW renameClass{};
        renameClass.lpfnWndProc = RenameHostProc;
        renameClass.hInstance = g_instance;
        renameClass.lpszClassName = L"PaperMessRenameHost";
        renameClass.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
        if (!RegisterClassW(&renameClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            GdiplusShutdown(token);
            token = 0;
            return false;
        }
        WNDCLASSW wc{};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = Proc;
        wc.hInstance = g_instance;
        wc.lpszClassName = L"PaperMessSidebar";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&wc))
        {
            GdiplusShutdown(token);
            token = 0;
            return false;
        }

        hwnd = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
            L"PaperMessSidebar",
            L"PaperMess",
            WS_POPUP | WS_CLIPCHILDREN,
            0, 0, HANDLE, HANDLE_H,
            nullptr, nullptr, g_instance, nullptr);

        if (!hwnd)
        {
            GdiplusShutdown(token);
            token = 0;
            return false;
        }

        const DWORD noBorder = 0xFFFFFFFEu;
        DwmSetWindowAttribute(hwnd, 34, &noBorder, sizeof(noBorder));
        UpdateSidebarAcrylic(true);
        Layout();

        return true;
    }

    void Stop()
    {
        if (contrastSample.valid())
        {
            contrastSample.wait();
            contrastSample = {};
        }
        if (hwnd)
            DestroyWindow(hwnd);
        if (token)
        {
            GdiplusShutdown(token);
            token = 0;
        }
    }

    void BenchmarkSlide(bool open) { BeginSlide(open); }
    bool BenchmarkStoreRestore(Note &note)
    {
        if (!SetVisible(note, false))
            return false;
        note.folder = 1;
        Refresh();
        const bool restored = SetVisible(note, true);
        note.folder = 0;
        Refresh();
        return restored;
    }

    // Isolated diagnostic; no production workspace or user cursor changes.
    unsigned TestDrawerPolish()
    {
        unsigned result = 0;
        HMENU blank = CreatePopupMenu(), inbox = CreatePopupMenu(), ordinary = CreatePopupMenu();
        if (blank && inbox && ordinary)
        {
            AppendBackgroundMenu(blank, 0);
            AppendFolderMenu(inbox, 0);
            g_folders.push_back(u"Drawer diagnostic");
            AppendFolderMenu(ordinary, unsigned(g_folders.size() - 1));
            g_folders.pop_back();
            auto hasSort = [](HMENU menu)
            {
                for (int i = 0; i < GetMenuItemCount(menu); ++i)
                {
                    HMENU sub = GetSubMenu(menu, i);
                    if (sub && GetMenuItemCount(sub) == 8 &&
                        GetMenuItemID(sub, 0) == M_SORT_NAME &&
                        GetMenuItemID(sub, 7) == M_SORT_DESC)
                        return true;
                }
                return false;
            };
            SortSpec spec;
            ApplySort(spec, M_SORT_SIZE);
            ApplySort(spec, M_SORT_DESC);
            if (hasSort(blank) && hasSort(inbox) && hasSort(ordinary) &&
                GetMenuState(inbox, M_NEW, MF_BYCOMMAND) == UINT(-1) &&
                GetMenuState(ordinary, M_NEW, MF_BYCOMMAND) != UINT(-1) &&
                spec.field == SortField::Size && spec.descending)
                result |= 1;
        }
        if (blank)
            DestroyMenu(blank);
        if (inbox)
            DestroyMenu(inbox);
        if (ordinary)
            DestroyMenu(ordinary);
        if (HandleReleaseTarget(false, false, 0) && !HandleReleaseTarget(true, false, 0) &&
            HandleReleaseTarget(false, true, 60) && !HandleReleaseTarget(true, true, -60) &&
            !HandleReleaseTarget(false, true, 12) && HandleReleaseTarget(true, true, -12) &&
            HANDLE > 2 * HANDLE_PAD && HANDLE_H >= HANDLE_GRIP_H)
            result |= 2;
        if (!Start())
            return result;
        auto settle = []()
        {
            const auto deadline = GetTickCount64() + 1500;
            while (sliding && GetTickCount64() < deadline)
            {
                MSG msg{};
                if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    if (msg.message == WM_QUIT)
                        break;
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                else
                    MsgWaitForMultipleObjectsEx(0, nullptr, 10, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            }
            return !sliding;
        };
        BeginSlide(true);
        RECT r{};
        bool open = settle() && expanded && GetWindowRect(hwnd, &r) && r.right - r.left == WIDTH;
        if (open)
        {
            UpdateWindow(hwnd);
            const bool sidebarHit = HitAt(80 + BODY_SHIFT, 92) == FOLDER_BASE;
            {
                Bitmap transparent(WIDTH, panelH, PixelFormat32bppPARGB);
                Bitmap solid(WIDTH, panelH, PixelFormat32bppPARGB);
                {
                    Graphics g(&transparent);
                    Draw(g, WIDTH, panelH, true);
                }
                {
                    Graphics g(&solid);
                    Draw(g, WIDTH, panelH, false);
                }
                Color a, b, grip;
                const bool backdrop = !AcrylicSurface::EffectsAllowed() || AcrylicSurface::Active(hwnd);
                if (transparent.GetPixel(40 + BODY_SHIFT, panelH - 24, &a) == Ok && a.GetAlpha() == 0 &&
                    solid.GetPixel(40 + BODY_SHIFT, panelH - 24, &b) == Ok && b.GetAlpha() == 255 &&
                    transparent.GetPixel(HANDLE / 2, panelH / 2, &grip) == Ok && grip.GetAlpha() == 255 && backdrop)
                    result |= 131072;
            }
            {
                Bitmap transparent(ModernPanel::W, ModernPanel::H, PixelFormat32bppPARGB);
                Bitmap solid(ModernPanel::W, ModernPanel::H, PixelFormat32bppPARGB);
                Note model;
                {
                    Graphics g(&transparent);
                    ModernPanel::Draw(g, model, true);
                }
                {
                    Graphics g(&solid);
                    ModernPanel::Draw(g, model, false);
                }
                Color a, b;
                if (transparent.GetPixel(12, 320, &a) == Ok && a.GetAlpha() == 0 &&
                    solid.GetPixel(12, 320, &b) == Ok && b.GetAlpha() == 255)
                    result |= 65536;
            }
            if (AcrylicMenu::Test(hwnd))
                result |= 262144;
            {
                Bitmap frame(ModernPanel::W, ModernPanel::H, PixelFormat32bppPARGB);
                Graphics g(&frame);
                Note n;
                ModernPanel::Draw(g, n);
                const bool controls = ModernPanel::HitAt(114, 254) == ModernPanel::DecorUnderline &&
                                      ModernPanel::HitAt(246, 254) == ModernPanel::DecorStrike &&
                                      ModernPanel::HitAt(146, 295) == ModernPanel::InkBase;
                if (sidebarHit && controls)
                    result |= 4;
            }
        }
        BeginSlide(false);
        const bool closed = settle() && !expanded && GetWindowRect(hwnd, &r) &&
                            r.right - r.left == HANDLE && r.bottom - r.top == HANDLE_H;
        HRGN region = CreateRectRgn(0, 0, 0, 0);
        const int gripTop = (HANDLE_H - HANDLE_GRIP_H) / 2;
        const int gripWidth = HANDLE - 2 * HANDLE_PAD;
        HRGN expected = CreateRoundRectRgn(HANDLE_PAD, gripTop, HANDLE - HANDLE_PAD,
                                           gripTop + HANDLE_GRIP_H, gripWidth, gripWidth);
        const bool grip = region && expected && GetWindowRgn(hwnd, region) != ERROR &&
                          EqualRgn(region, expected) && PtInRegion(region, HANDLE / 2, HANDLE_H / 2);
        if (region)
            DeleteObject(region);
        if (expected)
            DeleteObject(expected);
        if (open && closed && grip)
            result |= 8;
        // Auto-reveal and drag lifetime are tested with a real synthetic note below.
        // Real synthetic view, no user cursor movement and no workspace writes.
        if (closed && g_notes.empty())
        {
            const bool oldClickThrough = g_clickThrough;
            g_clickThrough = true;
            const size_t originalFolders = g_folders.size();
            const unsigned destination = unsigned(g_folders.size());
            g_folders.push_back(u"Drop diagnostic");
            g_folders.push_back(u"Direct folder diagnostic");
            folder = destination;
            folderScroll = 1;
            auto item = std::make_unique<Note>();
            item->title = L"Drop diagnostic note";
            item->text = L"Preserved after drop";
            item->folder = 0;
            item->width = item->height = 144;
            item->floating = false;
            const RECT work = Work();
            const POINT center{work.left + 180, work.top + 180};
            if (CreateNoteWindow(std::move(item), center))
            {
                Note &n = *g_notes.back();
                RECT handleRect{};
                if (GetWindowRect(hwnd, &handleRect))
                {
                    const POINT dragStart{work.left + 10, work.top + 10};
                    DragMove(n, dragStart);
                    const bool stayedClosed = !expanded && !sliding && incoming == &n;
                    // Move the actual paper's right edge into the grip while
                    // keeping the synthetic drag cursor on the paper center.
                    const RECT gripBox = GripCollisionBand(handleRect);
                    RECT noteRect{};
                    GetWindowRect(n.hwnd, &noteRect);
                    const POINT collisionCenter{gripBox.left - (n.width - 2 * MARGIN) / 2 + 2,
                                                (gripBox.top + gripBox.bottom) / 2};
                    SetWindowPos(n.hwnd, HWND_TOPMOST,
                                 collisionCenter.x - (noteRect.right - noteRect.left) / 2,
                                 collisionCenter.y - (noteRect.bottom - noteRect.top) / 2,
                                 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
                    const bool paperOnlyCollision = !PtInRect(&gripBox, collisionCenter) &&
                                                    PaperTouchesGrip(n, gripBox);
                    DragMove(n, collisionCenter);
                    const bool beganSlide = expanded && autoOpened && sliding;
                    const bool openedByContact = settle() && expanded && autoOpened;
                    if (stayedClosed && paperOnlyCollision && beganSlide && openedByContact)
                        result |= 16;
                    RECT drawerRect{};
                    if (openedByContact && GetWindowRect(hwnd, &drawerRect))
                    {
                        auto screen = [&](int x, int y)
                        { return POINT{drawerRect.left + BODY_SHIFT + x, drawerRect.top + y}; };
                        // The blank left margin and bottom margin were rejected by the old target.
                        const POINT blank = screen(22, panelH - 12);
                        const POINT row = screen(80, FolderTop() + 36 + 16);
                        const POINT outside = screen(8, 250);
                        const POINT createButton = screen(290, 37);
                        const bool targets = TargetAt(blank) == int(destination) &&
                                             TargetAt(row) == int(destination + 1) &&
                                             TargetAt(createButton) < 0 && TargetAt(outside) < 0 &&
                                             !DropCandidateAt(n, outside);
                        if (targets)
                            result |= 32;
                        // Add a stored row to test the actual active list pixels.
                        auto preview = std::make_unique<Note>();
                        preview->title = L"Stored example";
                        preview->folder = destination;
                        preview->wantsView = false;
                        g_notes.push_back(std::move(preview));
                        Refresh();
                        const bool aboveOnOpen = DragPairAboveDrawer(n);
                        // Simulate a drawer relayout/raise while the pointer is captured.
                        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        DragMove(n, blank);
                        if (aboveOnOpen && compactDrag)
                            result |= 512;
                        {
                            Bitmap frame(WIDTH, panelH, PixelFormat32bppPARGB);
                            {
                                Graphics image(&frame);
                                Draw(image, WIDTH, panelH);
                            }
                            const int listTop = NormalFolderEnd() + 42;
                            const int sampleX = 335 + BODY_SHIFT;
                            Color rowPixel, gapPixel, blankPixel;
                            constexpr ARGB activeColor = 0xFFDCECD9u;
                            if (frame.GetPixel(sampleX, listTop + 20, &rowPixel) == Ok &&
                                frame.GetPixel(sampleX, listTop + 51, &gapPixel) == Ok &&
                                frame.GetPixel(sampleX, listTop + 74, &blankPixel) == Ok &&
                                rowPixel.GetValue() == activeColor && gapPixel.GetValue() == activeColor &&
                                blankPixel.GetValue() == activeColor)
                                result |= 1024;
                        }
                        const bool candidate = DropCandidateAt(n, blank);
                        // Match the real capture-changed -> StoreDrop ordering.
                        CancelIncoming();
                        if (candidate)
                            StoreDrop(n);
                        const bool stored = candidate && !n.hwnd && !n.shadow &&
                                            !n.wantsView && n.folder == destination && n.text == L"Preserved after drop" &&
                                            settle() && !expanded && !incoming;
                        if (stored)
                            result |= 64;
                        if (stored)
                        {
                            n.wantsView = true;
                            if (AttachNoteView(n))
                            {
                                GetWindowRect(hwnd, &handleRect);
                                const POINT tabCursor{handleRect.left + HANDLE / 2,
                                                      (handleRect.top + handleRect.bottom) / 2};
                                DragMove(n, tabCursor);
                                const bool reopened = settle() && expanded && autoOpened;
                                const POINT awayCursor{work.left + 10, work.top + 10};
                                GetWindowRect(n.hwnd, &noteRect);
                                SetWindowPos(n.hwnd, HWND_TOPMOST, center.x - (noteRect.right - noteRect.left) / 2,
                                             center.y - (noteRect.bottom - noteRect.top) / 2, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
                                DragMove(n, awayCursor);
                                const bool retreated = !expanded && !autoOpened && incoming == &n;
                                const bool outsideRejected = !DropCandidateAt(n, awayCursor);
                                CancelIncoming();
                                if (reopened && retreated && outsideRejected && settle() && !expanded &&
                                    n.hwnd && n.wantsView && !incoming)
                                    result |= 128;
                                BeginSlide(true);
                                if (settle() && expanded && GetWindowRect(hwnd, &drawerRect))
                                {
                                    DragMove(n, screen(80, FolderTop() + 36 + 16));
                                    const bool direct = DropCandidateAt(n, screen(80, FolderTop() + 36 + 16));
                                    CancelIncoming();
                                    if (direct)
                                        StoreDrop(n);
                                    if (direct && n.folder == destination + 1 && !n.hwnd && !n.wantsView && expanded)
                                    {
                                        result |= 256;
                                        const POINT pickup = screen(100, NormalFolderEnd() + 42 + 18);
                                        const POINT motion{pickup.x + 5, pickup.y};
                                        const bool insideThreshold = !RowDragStarted(pickup, POINT{pickup.x + 4, pickup.y}) &&
                                                                     RowDragStarted(pickup, motion) && PtInRect(&drawerRect, motion);
                                        if (insideThreshold)
                                            result |= 2048;
                                        Extract(n, motion);
                                        RECT paperRect{};
                                        const bool extracted = n.hwnd && n.shadow && n.wantsView && n.dragging &&
                                                               GetCapture() == n.hwnd && incoming == &n && compactDrag &&
                                                               GetWindowRect(n.hwnd, &paperRect) &&
                                                               std::abs((paperRect.left + paperRect.right) / 2 - motion.x) <= 1 &&
                                                               std::abs((paperRect.top + paperRect.bottom) / 2 - motion.y) <= 1;
                                        const bool insideDrop = DropCandidateAt(n, motion);
                                        if (GetCapture() == n.hwnd)
                                            ReleaseCapture();
                                        if (insideDrop)
                                            StoreDrop(n);
                                        if (extracted && insideDrop && !n.hwnd && !n.wantsView &&
                                            n.folder == destination + 1 && expanded)
                                            result |= 4096;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            for (auto &n : g_notes)
                DetachNoteView(*n);
            g_notes.clear();
            g_clickThrough = oldClickThrough;
            g_folders.resize(originalFolders);
            folder = 0;
            CancelIncoming();
            expanded = false;
            reveal = HANDLE;
            Layout();
            ShutdownRenderScheduler();
        }
        // Exercise real EDIT controls through the double-click message.
        if (g_notes.empty())
        {
            const unsigned original = unsigned(g_folders.size());
            g_folders.push_back(u"Folder Alpha");
            folder = original;
            folderScroll = 1;
            auto n = std::make_unique<Note>();
            n->title = L"Note Beta";
            n->folder = original;
            n->wantsView = false;
            Note *item = n.get();
            g_notes.push_back(std::move(n));
            BeginSlide(true);
            if (settle() && expanded)
            {
                Refresh();
                Repaint();
                UpdateWindow(hwnd);
                auto doubleClick = [](int id)
                {
                    auto it = std::find_if(hits.begin(), hits.end(), [&](const auto &hit)
                                           { return hit.first == id; });
                    if (it == hits.end())
                        return false;
                    const RECT bounds = it->second;
                    const auto backdrop = AcrylicSurface::Current(hwnd);
                    SendMessageW(hwnd, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(bounds.left + 40, bounds.top + 12));
                    return GetFocus() == edit && IsWindowVisible(renameHost) &&
                           GetParent(edit) == renameHost && GetWindow(renameHost, GW_OWNER) == hwnd &&
                           !AcrylicSurface::Active(renameHost) && AcrylicSurface::Current(hwnd) == backdrop;
                };
                auto text = []()
                {wchar_t buf[PaperPersistence::MAX_TITLE+1]{};GetWindowTextW(edit,buf,int(std::size(buf)));return std::wstring(buf); };
                auto atEnd = [](size_t length)
                {DWORD a=0,b=0;SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&a),reinterpret_cast<LPARAM>(&b));return a==length&&b==length; };
                if (doubleClick(FOLDER_BASE + int(original)) && renameFolder == int(original) &&
                    text() == L"Folder Alpha" && atEnd(12))
                {
                    SendMessageW(edit, EM_SETSEL, 7, 8);
                    SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"O"));
                    FinishNoteName(true);
                    if (g_folders[original] == u"Folder Olpha" && !IsWindowVisible(renameHost))
                        result |= 8192;
                }
                Refresh();
                Repaint();
                UpdateWindow(hwnd);
                if (doubleClick(ROW_BASE) && renamingNote == item && text() == L"Note Beta" && atEnd(9))
                {
                    SendMessageW(edit, EM_SETSEL, 5, 6);
                    SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"Z"));
                    FinishNoteName(true);
                    if (item->title == L"Note Zeta" && !IsWindowVisible(renameHost))
                        result |= 16384;
                }
                BeginNoteName(*item);
                SetWindowTextW(edit, L"");
                FinishNoteName(true);
                const bool keepEmpty = item->title == L"Note Zeta";
                BeginNoteName(*item);
                SetWindowTextW(edit, L"Cancelled");
                FinishNoteName(false);
                if (keepEmpty && item->title == L"Note Zeta")
                    result |= 32768;
            }
            FinishNoteName(false);
            selected = nullptr;
            g_notes.clear();
            g_folders.resize(original);
            folder = 0;
            folderScroll = 1;
            Refresh();
        }
        Stop();
        folderSort.clear();
        return result;
    }
} // Sidebar
void RefreshSidebar() { Sidebar::Refresh(); }
bool SidebarBlocksWindowDrop(POINT p)
{
    RECT r{};
    return Sidebar::hwnd && GetWindowRect(Sidebar::hwnd, &r) && PtInRect(&r, p);
}
void SidebarDragMove(Note &n, POINT p) { Sidebar::DragMove(n, p); }
bool SidebarDropCandidate(Note &n) { return Sidebar::DropCandidate(n); }
bool SidebarSliding() { return Sidebar::sliding; }
void SidebarSlideStep() { Sidebar::SlideStep(); }
void SidebarStoreDrop(Note &n) { Sidebar::StoreDrop(n); }
void SidebarCancelDrag(Note &n)
{
    if (Sidebar::incoming == &n)
        Sidebar::CancelIncoming();
}
