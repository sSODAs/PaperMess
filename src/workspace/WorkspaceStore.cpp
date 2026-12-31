#include "workspace/WorkspaceStore.h"
#include "text/RichText.h"
#include <chrono>
#include <fstream>
#include <future>
namespace WorkspaceStore
{
    using namespace PaperPersistence;
    inline std::filesystem::path dir;
    inline Bytes lastGood;
    bool enabled = false;
    static bool repair = false;

    // At most one background auto-save. Both writers use the same .tmp names, so
    // every synchronous save waits for this one first.
    static std::future<bool> pendingWrite;
    static Bytes pendingBytes;

    static bool WriteSnapshot(const std::filesystem::path &folder, const Bytes &backup, const Bytes &bytes)
    {
        return AtomicWrite(folder / L"workspace.backup.pmws", backup) &&
               AtomicWrite(folder / L"workspace.pmws", bytes);
    }

    // UI thread only. lastGood advances only after the write succeeded.
    static void FinishWrite(bool wait)
    {
        if (!pendingWrite.valid() ||
            (!wait && pendingWrite.wait_for(std::chrono::seconds(0)) != std::future_status::ready))
            return;
        if (pendingWrite.get())
        {
            lastGood = std::move(pendingBytes);
            repair = false;
        }
        else
            OutputDebugStringW(L"PaperMess: auto-save failed.\n");
        pendingBytes.clear();
    }

    static bool Interacting()
    {
        for (const auto &n : g_notes)
            if (n->dragging || n->rotating || n->resizing || n->bendingClock)
                return true;
        return false;
    }

    static_assert(PaperFormat::MIN_SIZE == 144 && PaperFormat::MAX_SIZE == 624);
    static_assert(std::size(PaperFormat::FONTS) == 6 && COLOR_COUNT == 5);
    static_assert(MAX_NOTE_LENGTH == MAX_TEXT);
    inline Style ToStyle(NoteStyle s) { return {uint32_t(s.size), uint32_t(s.face), uint32_t(s.ink), uint32_t(s.weight), uint32_t(s.decoration), s.highlight}; }
    inline NoteStyle FromStyle(const Style &s) { return {int(s.size), int(s.face), COLORREF(s.ink), int(s.weight), int(s.decoration), s.highlight}; }
    bool Capture(Workspace &ws)
    {
        std::vector<Note *> ordered;
        if (!OrderedNotes(ordered))
            return false;
        ws.folders = g_folders;
        ws.reserve(ordered.size());
        for (auto it = ordered.begin(); it != ordered.end(); ++it)
        {
            Note &n = **it;
            if (!SnapshotNoteView(n))
                return false;
            Record r;
            // An external window binding is session-local. On next launch, recover it as stored.
            r.folder = n.folder;
            r.wantsView = n.wantsView && !n.targetWindow;
            r.floating = n.floating;
            r.title.assign(n.title.begin(), n.title.end());
            r.imageFile.assign(n.imageFile.begin(), n.imageFile.end());
            r.imageTransform=n.imageTransform;
            r.imageBehindText=n.imageBehindText;
            r.modified = n.modified;
            r.x = int32_t(n.center.x);
            r.y = int32_t(n.center.y);
            r.width = n.width;
            r.height = n.height;
            r.color = n.colorIndex;
            r.hAlign = n.horizontalAlign;
            r.vAlign = n.verticalAlign;
            r.base = ToStyle(RichText::Default(n));
            r.angle = std::remainder(n.angle, 2.0 * PAPER_PI);
            // A note in flight saves its original resting curvature, never a transient bend.
            r.rest = n.restCurvature;
            r.text.assign(n.text.begin(), n.text.end());
            r.styles.reserve(n.text.size());
            r.paragraphs.reserve(n.text.size() + 1);
            for (size_t i = 0; i < n.text.size(); ++i)
                r.styles.push_back(ToStyle(RichText::At(n, i)));
            for (size_t i = 0; i <= n.text.size(); ++i)
                r.paragraphs.push_back(uint32_t(RichText::AlignAt(n, i)));
            ws.push_back(std::move(r));
        }
        return true;
    }
    inline POINT VisibleCenter(const Record &r)
    {
        POINT p{LONG(r.x), LONG(r.y)};
        if (MonitorFromPoint(p, MONITOR_DEFAULTTONULL))
            return p;
        HMONITOR monitor = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (monitor && GetMonitorInfoW(monitor, &mi))
        {
            auto clampAxis = [](LONG v, LONG low, LONG high, LONG half)
            {
                if (int64_t(high) - low <= int64_t(half) * 2)
                    return LONG((int64_t(low) + high) / 2);
                return std::clamp(v, LONG(low + half), LONG(high - half));
            };
            p.x = clampAxis(p.x, mi.rcWork.left, mi.rcWork.right, LONG(r.width / 2));
            p.y = clampAxis(p.y, mi.rcWork.top, mi.rcWork.bottom, LONG(r.height / 2));
        }
        return p;
    }
    inline bool Restore(const Workspace &ws)
    {
        g_folders = ws.folders;
        for (const auto &r : ws)
        {
            auto n = std::make_unique<Note>();
            n->width = int(r.width);
            n->height = int(r.height);
            n->colorIndex = int(r.color);
            n->horizontalAlign = int(r.hAlign);
            n->verticalAlign = int(r.vAlign);
            n->fontSize = int(r.base.size);
            n->fontIndex = int(r.base.face);
            n->inkColor = COLORREF(r.base.ink);
            n->fontWeight = int(r.base.weight);
            n->fontDecoration = int(r.base.decoration);
            n->modified = r.modified;
            n->angle = r.angle;
            n->restCurvature = r.rest;
            n->folder = r.folder;
            n->wantsView = r.wantsView;
            n->floating = r.floating;
            n->title.assign(r.title.begin(), r.title.end());
            n->imageFile.assign(r.imageFile.begin(), r.imageFile.end());
            n->imageTransform=r.imageTransform;
            n->imageBehindText=r.imageBehindText;
            n->text.assign(r.text.begin(), r.text.end());
            n->anchor = n->caret = n->text.size();
            for (auto &s : r.styles)
                n->richStyles.push_back(FromStyle(s));
            for (auto a : r.paragraphs)
                n->paragraphStyles.push_back(int(a));
            if (!CreateNoteWindow(std::move(n), VisibleCenter(r)))
                return false;
            if (g_notes.back()->hwnd)
                BringNoteToFront(*g_notes.back());
        }
        return true;
    }
    void Start(bool createDefault)
    {
        dir = Directory();
        std::error_code ec;
        if (!dir.empty())
            std::filesystem::create_directories(dir, ec);
        if (dir.empty() || ec)
        {
            MessageBoxW(nullptr, L"Cannot open the workspace folder. Auto-save is disabled for this session.", L"PaperMess", MB_OK | MB_ICONWARNING);
            if (createDefault) CreateNote();
            return;
        }
        Workspace ws;
        Bytes b;
        auto status = Read(dir / L"workspace.pmws", b, ws);
        if (status != ReadStatus::Valid)
        {
            auto backup = Read(dir / L"workspace.backup.pmws", b, ws);
            if (backup == ReadStatus::Valid)
            {
                repair = true;
                MessageBoxW(nullptr, L"The main workspace could not be read. Restoring the last valid backup.", L"PaperMess", MB_OK | MB_ICONWARNING);
            }
            else if (status == ReadStatus::Missing && backup == ReadStatus::Missing)
            {
                enabled = true;
                if (createDefault) CreateNote();
                return;
            }
            else
            {
                MessageBoxW(nullptr, L"Neither workspace nor backup could be read. Existing files are protected; auto-save is disabled for this session.", L"PaperMess", MB_OK | MB_ICONWARNING);
                if (createDefault) CreateNote();
                return;
            }
        }
        lastGood = std::move(b);
        if (!Restore(ws))
        {
            MessageBoxW(nullptr, L"Workspace restore was incomplete. Auto-save is disabled to protect the original files.", L"PaperMess", MB_OK | MB_ICONWARNING);
            return;
        }
        enabled = true;
    }
}

bool SaveWorkspace()
{
    using namespace WorkspaceStore;
    FinishWrite(true);
    if (!enabled)
        return true;
    PaperPersistence::Workspace ws;
    PaperPersistence::Bytes bytes;
    if (!Capture(ws) || !PaperPersistence::Encode(ws, bytes))
        return false;
    if (!repair && bytes == lastGood)
        return true;
    // Backup is always a previously validated snapshot, not an unchecked primary file.
    if (!WriteSnapshot(dir, lastGood.empty() ? bytes : lastGood, bytes))
        return false;
    lastGood = std::move(bytes);
    repair = false;
    return true;
}

// Periodic save. Two flushed writes took ~19 ms (45 ms worst) on the UI thread,
// a visible hitch every 2 s, so the disk work runs on a background thread.
bool AutoSaveWorkspace()
{
    using namespace WorkspaceStore;
    FinishWrite(false);
    if (!enabled || pendingWrite.valid())
        return true; // Still writing: the next tick picks up newer changes.
    // Leave an active gesture alone, but never postpone for more than 30 s.
    static int postponed = 0;
    if (Interacting() && ++postponed < 15)
        return true;
    postponed = 0;
    PaperPersistence::Workspace ws;
    PaperPersistence::Bytes bytes;
    if (!Capture(ws) || !PaperPersistence::Encode(ws, bytes))
        return false;
    if (!repair && bytes == lastGood)
        return true;
    pendingBytes = bytes;
    try
    {
        pendingWrite = std::async(std::launch::async,
                                  [folder = dir, backup = lastGood.empty() ? bytes : lastGood, data = std::move(bytes)]
                                  { return WriteSnapshot(folder, backup, data); });
    }
    catch (const std::system_error &)
    {
        pendingBytes.clear();
        return SaveWorkspace(); // No thread available: save synchronously.
    }
    return true;
}

// In-memory capture -> serialize -> restore. No real workspace reads/writes.
int RunStartupRestoreTest()
{
    using namespace PaperPersistence;
    struct Case { const char* name; const wchar_t* title; bool floating, wanted, bound, live, restore; };
    constexpr Case cases[] = {
        {"desktop_visible", L"Desktop visible", false, true, false, true, true},
        {"floating_visible", L"Floating visible", true, true, false, true, true},
        {"desktop_stored", L"Desktop stored", false, false, false, false, false},
        {"floating_stored", L"Floating stored", true, false, false, false, false},
        {"window_visible", L"Window visible", false, true, true, true, false},
        {"window_suspended", L"Window suspended", false, true, true, false, false},
        {"desktop_temp_hidden", L"Desktop temporary hidden", false, true, false, false, true}
    };
    if (!g_notes.empty() || WorkspaceStore::enabled) return 3;
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0)) return 3;
    const POINT center{(work.left+work.right)/2,(work.top+work.bottom)/2};
    g_clickThrough = true;
    g_folders = {u"Inbox",u"Work"};
    for (size_t i=0;i<std::size(cases);++i) {
        const auto& c=cases[i];
        auto n=std::make_unique<Note>();
        n->title=c.title; n->text=L"Startup recovery content";
        n->folder=1; n->floating=c.floating; n->wantsView=c.wanted;
        n->width=204; n->height=204; n->fontWeight=700;
        // Preserve saved flat, subtle and pronounced paper styles across startup.
        n->restCurvature = i % 3 == 0 ? 0. : i % 3 == 1 ? PaperBending::STYLE_TWO : PaperBending::MAX_ANGLE;
        n->center={center.x+LONG(i)*4,center.y};
        Note* p=n.get(); g_notes.push_back(std::move(n));
        if (c.live && !AttachNoteView(*p)) return 3;
        // Non-null synthetic binding is sufficient for capture-policy testing.
        // It is never used to move or attach to an actual external window.
        if (c.bound) p->targetWindow=GetDesktopWindow();
    }
    Workspace before, decoded;
    Bytes data;
    if (!WorkspaceStore::Capture(before) || !Encode(before,data) || !Decode(data,decoded)) return 3;
    for (auto& n:g_notes) if (!DetachNoteView(*n)) return 3;
    g_notes.clear();
    if (!WorkspaceStore::Restore(decoded)) return 3;
    std::error_code ec;
    std::filesystem::create_directories(L"outputs",ec);
    if (ec) return 2;
    std::ofstream out(std::filesystem::path(L"outputs/startup_restore_test.csv"),std::ios::trunc);
    if (!out) return 2;
    out<<"case,expected_visible,actual_visible,stored,binding_cleared,content_preserved,status\n";
    bool all=g_notes.size()==std::size(cases) && g_folders==decoded.folders;
    for (const auto& c:cases) {
        const auto it=std::find_if(g_notes.begin(),g_notes.end(),[&](const auto& n){return n->title==c.title;});
        const std::wstring title=c.title;
        const std::u16string savedTitle(title.begin(),title.end());
        const auto rec=std::find_if(decoded.begin(),decoded.end(),[&](const auto& r){return r.title==savedTitle;});
        Note* n=it==g_notes.end()?nullptr:it->get();
        const bool visible=n&&n->hwnd&&n->shadow&&IsWindow(n->hwnd)&&IsWindow(n->shadow)&&IsWindowVisible(n->hwnd);
        const bool stored=n&&!n->wantsView&&!n->hwnd&&!n->shadow;
        const bool cleared=n&&!n->targetWindow;
        const bool content=n&&rec!=decoded.end()&&n->folder==1&&n->floating==c.floating&&
            n->text==L"Startup recovery content"&&n->fontWeight==700&&n->width==204&&n->height==204&&
            n->center.x==rec->x&&n->center.y==rec->y&&n->restCurvature==rec->rest&&
            (!n->hwnd||n->bending.rest==rec->rest);
        const bool ok=n&&visible==c.restore&&stored==!c.restore&&cleared&&content&&n->wantsView==c.restore;
        out<<c.name<<','<<c.restore<<','<<visible<<','<<stored<<','<<cleared<<','<<content<<','<<(ok?"ok":"fail")<<'\n';
        all=all&&ok;
    }
    for (auto& n:g_notes) if (!DetachNoteView(*n)) all=false;
    g_notes.clear(); ShutdownRenderScheduler();
    return all&&out?0:4;
}
// Isolated process-kill test: never opens the real user workspace.
int RunCrashRecoveryTest(bool writer)
{
    using namespace PaperPersistence;
    const wchar_t* root = _wgetenv(L"PAPERMESS_CRASH_TEST_DIR");
    if (!root || !*root) return 2;
    WorkspaceStore::dir = std::filesystem::path(root);
    std::error_code ec;
    std::filesystem::create_directories(WorkspaceStore::dir, ec);
    if (ec) return 2;
    auto primary = WorkspaceStore::dir / L"workspace.pmws";
    auto backup = WorkspaceStore::dir / L"workspace.backup.pmws";
    if (writer) {
        auto n = std::make_unique<Note>();
        n->title = L"Crash test"; n->text = L"First saved snapshot";
        n->wantsView = false; n->center = {200,200};
        g_notes.push_back(std::move(n));
        WorkspaceStore::enabled = true;
        if (!SaveWorkspace()) return 3;
        g_notes[0]->text = L"Latest saved snapshot";
        if (!AutoSaveWorkspace()) return 3;
        WorkspaceStore::FinishWrite(true);
        g_notes[0]->text = L"Unsaved edit";
        { std::ofstream ready(WorkspaceStore::dir / L"ready"); ready << "ready"; }
        Sleep(INFINITE); // Parent terminates this process, no normal shutdown.
        return 4;
    }
    Workspace ws; Bytes bytes;
    if (Read(primary, bytes, ws) != ReadStatus::Valid || ws.size()!=1 || ws[0].text != u"Latest saved snapshot") return 5;
    if (!WorkspaceStore::Restore(ws) || g_notes.size()!=1 || g_notes[0]->text != L"Latest saved snapshot") return 6;
    g_notes.clear();
    if (Read(backup, bytes, ws) != ReadStatus::Valid || ws.size()!=1 || ws[0].text != u"First saved snapshot") return 7;
    { std::ofstream damaged(primary, std::ios::binary|std::ios::trunc); damaged << "interrupted"; }
    if (Read(primary, bytes, ws) != ReadStatus::Invalid || Read(backup, bytes, ws) != ReadStatus::Valid) return 8;
    if (!WorkspaceStore::Restore(ws) || g_notes.size()!=1 || g_notes[0]->text != L"First saved snapshot") return 9;
    g_notes.clear();
    return 0;
}