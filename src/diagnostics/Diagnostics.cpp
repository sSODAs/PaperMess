#include "app/AppContext.h"
#include "render/NoteRenderer.h"
#include "render/SharedGpuRenderer.h"
#include "text/RichText.h"
#include "workspace/WorkspaceStore.h"
#include "diagnostics/PaperBenchmark.h"
#include "diagnostics/HardwareMonitor.h"
#include "render/PaperMesh.h"
#include "image/ImageTexture.h"

namespace Sidebar
{
    void BenchmarkSlide(bool open);
    bool BenchmarkStoreRestore(Note &note);
}

int RunWindowAttachmentTest()
{
    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);
    if (ec)
        return 2;
    std::ofstream out(std::filesystem::path(L"outputs/window_attachment_test.csv"), std::ios::trunc);
    if (!out)
        return 2;
    out << "phase,attached,bound,wants_view,center_x,center_y,status\n";
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0))
        return 3;
    const int x = work.left + 30, y = work.top + 30;
    HWND host = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"PaperMess synthetic host", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, x, y, 500, 420, nullptr, nullptr, g_instance, nullptr);
    if (!host)
        return 3;
    ShowWindow(host, SW_SHOWNOACTIVATE);
    auto note = std::make_unique<Note>();
    note->title = L"Lifecycle test";
    note->text = L"Preserved";
    note->floating = false;
    note->width = 160;
    note->height = 160;
    note->targetWindow = host;
    note->targetTid = GetWindowThreadProcessId(host, &note->targetPid);
    note->targetOffsetX = 120;
    note->targetOffsetY = 120;
    Note *n = note.get();
    g_notes.push_back(std::move(note));
    g_clickThrough = true;
    bool all = true;
    auto check = [&](const char *phase, bool visible, bool bound, bool wanted, bool operation = true)
    {
        WindowAttachments::Apply();
        const bool live = n->hwnd && n->shadow && IsWindow(n->hwnd) && IsWindow(n->shadow) && IsWindowVisible(n->hwnd);
        bool ok = operation && (visible ? live : (!n->hwnd && !n->shadow && !n->bendingClock)) && bool(n->targetWindow) == bound && n->wantsView == wanted && n->title == L"Lifecycle test" && n->text == L"Preserved";
        if (visible && bound)
        {
            RECT rect{};
            POINT expected{};
            ok = ok && GetWindowRect(host, &rect) && WindowAttachments::PlaceCenter(*n, rect, expected) && n->center.x == expected.x && n->center.y == expected.y;
        }
        out << phase << ',' << live << ',' << bool(n->targetWindow) << ',' << n->wantsView << ',' << n->center.x << ',' << n->center.y << ',' << (ok ? "ok" : "failed") << '\n';
        out.flush();
        all = all && ok;
    };
    check("attach", true, true, true);
    check("move", true, true, true, SetWindowPos(host, nullptr, x + 40, y + 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE);
    check("small", false, true, true, SetWindowPos(host, nullptr, 0, 0, 100, 100, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE);
    check("resize_restore", true, true, true, SetWindowPos(host, nullptr, 0, 0, 500, 420, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE);
    ShowWindow(host, SW_MINIMIZE);
    check("minimize", false, true, true, IsIconic(host) != FALSE);
    ShowWindow(host, SW_RESTORE);
    check("restore", true, true, true);
    ShowWindow(host, SW_HIDE);
    check("hide", false, true, true);
    ShowWindow(host, SW_SHOWNOACTIVATE);
    check("show", true, true, true);
    g_hidden = true;
    check("global_hide", false, true, true);
    g_hidden = false;
    check("global_restore", true, true, true);
    const bool destroyed = DestroyWindow(host) != FALSE;
    check("close", false, false, false, destroyed);
    if (n->hwnd)
        DetachNoteView(*n);
    g_notes.clear();
    g_hidden = false;
    return all && out ? 0 : 4;
}

int RunViewLifecycleTest()
{
    using namespace PaperPersistence;
    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);
    if (ec)
        return 2;
    std::ofstream out(std::filesystem::path(L"outputs/view_lifecycle_test.csv"), std::ios::trunc);
    if (!out)
        return 2;
    out << "cycle,entity_count,detached,old_windows_gone,model_preserved,reattached,snapshot_equal,user_after_detach,gdi_after_detach,status\n";
    g_clickThrough = true;
    auto n = std::make_unique<Note>();
    n->text = L"PaperMess lifecycle \u0e17\u0e14\u0e2a\u0e2d\u0e1a\nSecond line";
    n->width = 320;
    n->height = 244;
    n->colorIndex = 2;
    n->angle = .31;
    n->restCurvature = .45;
    n->fontSize = 16;
    n->horizontalAlign = 1;
    n->verticalAlign = 2;
    RichText::Sync(*n);
    n->richStyles[0] = {23, 1, RGB(10, 20, 30)};
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0))
        return 3;
    if (!CreateNoteWindow(std::move(n), POINT{(work.left + work.right) / 2, (work.top + work.bottom) / 2}))
        return 3;
    Note *entity = g_notes.front().get();
    Workspace initial;
    Bytes expected;
    if (!WorkspaceStore::Capture(initial) || !Encode(initial, expected))
        return 3;
    bool all = true;
    for (int cycle = 1; cycle <= 20 && all; ++cycle)
    {
        HWND oldNote = entity->hwnd, oldShadow = entity->shadow;
        const NoteData before = static_cast<const NoteData &>(*entity);
        const bool detached = DetachNoteView(*entity);
        const bool gone = detached && !entity->hwnd && !entity->shadow && !IsWindow(oldNote) && !IsWindow(oldShadow) && entity->bendingClock == 0;
        const bool preserved = g_notes.size() == 1 && g_notes.front().get() == entity &&
                               entity->text == before.text && entity->richStyles == before.richStyles && entity->paragraphStyles == before.paragraphStyles &&
                               entity->width == before.width && entity->height == before.height && entity->angle == before.angle &&
                               entity->restCurvature == before.restCurvature && entity->center.x == before.center.x && entity->center.y == before.center.y;
        const auto resources = PaperBenchmark::Sample();
        const bool attached = gone && AttachNoteView(*entity) && IsWindow(entity->hwnd) && IsWindow(entity->shadow);
        Workspace restored;
        Bytes after;
        const bool equal = attached && WorkspaceStore::Capture(restored) && Encode(restored, after) && after == expected;
        all = detached && gone && preserved && attached && equal;
        out << cycle << ',' << g_notes.size() << ',' << detached << ',' << gone << ',' << preserved << ',' << attached << ',' << equal << ','
            << resources.user << ',' << resources.gdi << ',' << (all ? "ok" : "failed") << '\n';
        out.flush();
        if (!PaperBenchmark::Pump())
            all = false;
    }
    if (entity->hwnd)
        DetachNoteView(*entity);
    g_notes.clear();
    return all && out ? 0 : 4;
}

// Synthetic lazy-allocation gate. No production workspace I/O.
int RunLazyResourceTest()
{
    using namespace PaperPersistence;
    using namespace PaperBenchmark;
    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);
    if (ec)
        return 2;
    std::ofstream out(std::filesystem::path(L"outputs/lazy_resource_test.csv"), std::ios::trunc);
    if (!out)
        return 2;
    out << "entities,cycle,phase,attached,shadow_windows,user_handles,gdi_handles,working_mib,private_mib,snapshot_equal,no_detached_timers,status\n";
    g_clickThrough = true;
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0))
        return 3;
    bool all = true;
    for (int count : {100, 500})
    {
        for (int i = 0; i < count; ++i)
        {
            auto n = std::make_unique<Note>();
            n->text = L"Synthetic note " + std::to_wstring(i) + L"\nSecond line";
            n->colorIndex = i % COLOR_COUNT;
            n->angle = (i % 5 - 2) * .06;
            n->center = {LONG((int64_t(work.left) + work.right) / 2 + (i % 5) * 12), LONG((int64_t(work.top) + work.bottom) / 2)};
            n->wantsView = i < 5;
            RichText::Sync(*n);
            g_notes.push_back(std::move(n));
        }
        Workspace initial;
        Bytes expected;
        if (!WorkspaceStore::Capture(initial) || !Encode(initial, expected))
            return 3;
        auto row = [&](int cycle, const char *name, int expectedViews, bool operation)
        {
            int views = 0, shadows = 0;
            bool timers = true;
            for (const auto &n : g_notes)
            {
                if (n->hwnd && IsWindow(n->hwnd))
                    ++views;
                if (n->shadow && IsWindow(n->shadow))
                    ++shadows;
                if (!n->hwnd && (n->shadow || n->bendingClock || n->bending.active))
                    timers = false;
            }
            Workspace ws;
            Bytes bytes;
            const bool equal = WorkspaceStore::Capture(ws) && Encode(ws, bytes) && bytes == expected;
            const auto r = Sample();
            const bool ok = operation && int(g_notes.size()) == count && views == expectedViews && shadows == expectedViews && equal && timers && r.valid;
            out << count << ',' << cycle << ',' << name << ',' << views << ',' << shadows << ',' << r.user << ',' << r.gdi << ',' << r.workingMiB << ',' << r.privateMiB << ',' << equal << ',' << timers << ',' << (ok ? "ok" : "failed") << '\n';
            out.flush();
            return ok && bool(out);
        };
        all = row(0, "data_only", 0, true);
        if (all)
            all = row(0, "show_five", 5, SetWorkspaceHidden(false) && Wait(200));
        for (int cycle = 1; cycle <= 3 && all; ++cycle)
        {
            all = row(cycle, "hidden", 0, SetWorkspaceHidden(true) && Wait(200));
            if (all)
                all = row(cycle, "restored", 5, SetWorkspaceHidden(false) && Wait(200));
        }
        if (all)
            all = row(4, "final_hidden", 0, SetWorkspaceHidden(true) && Wait(200));
        for (auto &n : g_notes)
            if (n->hwnd)
                DetachNoteView(*n);
        g_notes.clear();
        g_hidden = false;
        if (!all)
            break;
    }
    return all && out ? 0 : 4;
}

// Isolated synthetic workspace. Never calls WorkspaceStore::Start or SaveWorkspace.
int RunRenderCacheTest()
{
    using namespace PaperBenchmark;
    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);
    if (ec)
        return 2;
    std::ofstream out(std::filesystem::path(L"outputs/render_cache_test.csv"), std::ios::trunc);
    if (!out)
        return 2;
    out << "test,texture_hits,texture_misses,shadow_hits,shadow_misses,status\n";
    g_renderCacheEnabled = true;
    g_textureCache.Clear();
    g_clickThrough = true;
    auto model = std::make_unique<Note>();
    model->text = L"PaperMess \u0e17\u0e14\u0e2a\u0e2d\u0e1a\nCache test";
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0))
        return 2;
    bool all = CreateNoteWindow(std::move(model), POINT{(work.left + work.right) / 2, (work.top + work.bottom) / 2});
    if (!all || g_notes.empty())
        return 3;
    Note &n = *g_notes.back();
    auto check = [&](const char *name, auto &&f)
    {Begin();bool ok=f();enabled=false;
        out<<name<<','<<textureHits<<','<<textureMisses<<','<<shadowHits<<','<<shadowMisses<<','<<(ok?"ok":"fail")<<'\n';out.flush();all=all&&ok; };
    auto frame = [&](bool tex, bool shade)
    { return RenderNote(n) && textureHits == uint64_t(tex) && textureMisses == uint64_t(!tex) && shadowHits == uint64_t(shade) && shadowMisses == uint64_t(!shade); };
    check("attach", [&]()
          { return n.shadowReady && n.shadowStamp.has_value() && g_textureCache.Size() == 1; });
    check("unchanged", [&]()
          { return frame(true, true); });
    check("text_change", [&]()
          {n.text+=L"!";return frame(false,true); });
    check("weight_change", [&]()
          {RichText::Apply(n,&NoteStyle::weight,700);return frame(false,true); });
    check("selection", [&]()
          {n.editing=true;n.anchor=0;n.caret=3;return frame(false,true); });
    check("selection_unchanged", [&]()
          { return frame(true, true); });
    check("end_selection", [&]()
          {n.editing=false;n.anchor=n.caret=n.text.size();return frame(false,true); });
    check("rotation", [&]()
          {n.angle=.21;return frame(true,false); });
    check("curvature", [&]()
          {n.bending.lift=8.;return frame(true,false); });
    check("curvature_unchanged", [&]()
          { return frame(true, true); });
    check("resize", [&]()
          {n.width+=20;return frame(false,false); });
    check("texture_pixels", [&]()
          {auto key=TextureKeyFor(n);auto* cached=g_textureCache.Find(&n,key);if(!cached)return false;
        HDC dc=GetDC(nullptr);if(!dc)return false;std::vector<uint32_t> fresh;bool richOK=false;
        bool ok=BuildPaperTexture(n,dc,fresh,richOK);ReleaseDC(nullptr,dc);return ok&&richOK&&fresh==*cached; });
    check("detach", [&]()
          { return DetachNoteView(n) && !n.hwnd && !n.shadow && g_textureCache.Size() == 0 && !n.shadowStamp; });
    check("reattach", [&]()
          { return AttachNoteView(n) && g_textureCache.Size() == 1 && n.shadowReady && n.shadowStamp.has_value() && textureMisses == 1 && shadowMisses == 1; });
    if (n.hwnd)
        DetachNoteView(n);
    g_notes.clear();
    g_textureCache.Clear();
    return all && out ? 0 : 4;
}

int RunPerformanceBaseline(bool cached, const wchar_t *output)
{
    using namespace PaperBenchmark;
    g_renderCacheEnabled = cached;
    g_textureCache.Clear();
    std::ofstream out;
    if (!Open(out, output))
        return 2;
    g_clickThrough = true; // Prevent clicks on the synthetic test notes.
    auto clear = []()
    {
        for (auto &n : g_notes)
            if (IsWindow(n->hwnd))
                DestroyWindow(n->hwnd);
        g_notes.clear();
    };
    auto phase = [&](int n, const char *name, int active, auto &&work)
    {
        Begin();
        const auto start = Clock::now();
        const auto before = Sample();
        const bool ok = work();
        Row(out, n, name, active, start, before, ok);
        return ok && bool(out);
    };
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0))
        return 3;
    const bool extended = _wgetenv(L"PAPERMESS_MATRIX") != nullptr;
    if (extended)
    {
        g_folders.push_back(u"Benchmark");
        if (!Sidebar::Start())
            return 3;
    }
    bool ok = phase(0, "initial", 0, [&]()
                    { return Wait(250); });
    for (int count : {1, 10, 25, 50, 100})
    {
        if (!ok)
            break;
        ok = phase(count, "create", 0, [&]()
                   {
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
            return true; });
        if (!ok)
            break;
        if (!Wait(500))
        {
            ok = false;
            break;
        }
        auto run = [&](int active, double duration)
        {
            std::vector<RECT> positions(active);
            for (int i = 0; i < active; ++i)
            {
                if (!GetWindowRect(g_notes[i]->hwnd, &positions[i]))
                    return false;
                ResetDragMotion(*g_notes[i]);
            }
            const auto start = Clock::now();
            double nextMove = 0., nextSave = 2000.;
            while (true)
            {
                const double elapsed = Millis(Clock::now() - start);
                if (elapsed >= duration)
                    break;
                if (!Pump())
                    return false;
                if (elapsed >= nextMove && active)
                {
                    nextMove = elapsed + 33.;
                    for (int i = 0; i < active; ++i)
                    {
                        auto &n = *g_notes[i];
                        RECT previous{};
                        if (!GetWindowRect(n.hwnd, &previous))
                            return false;
                        int x = positions[i].left + int(std::lround(36. * std::sin(elapsed * .009 + i)));
                        int y = positions[i].top + int(std::lround(12. * std::sin(elapsed * .007 + i)));
                        if (x == previous.left && y == previous.top)
                            continue;
                        if (!SetWindowPos(n.hwnd, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE))
                            return false;
                        ApplyMovePeel(n, double(x) - previous.left, double(y) - previous.top);
                    }
                }
                if (elapsed >= nextSave)
                {
                    nextSave = elapsed + 2000.;
                    Scope timer(Kind::Snapshot);
                    PaperPersistence::Workspace ws;
                    PaperPersistence::Bytes bytes;
                    if (!WorkspaceStore::Capture(ws) || !PaperPersistence::Encode(ws, bytes))
                        return false;
                }
                MsgWaitForMultipleObjectsEx(0, nullptr, 5, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            }
            return true;
        };
        ok = phase(count, "idle", 0, [&]()
                   { return run(0, 4000.); });
        if (ok)
            ok = phase(count, "drag_one", 1, [&]()
                       { return run(1, 5000.); });
        if (ok)
            ok = phase(count, "settle_one", 1, [&]()
                       {FinishPeelGesture(*g_notes[0]);return Wait(3000.); });
        const int multi = std::min(count, 5);
        if (ok && multi > 1)
            ok = phase(count, "drag_multi", multi, [&]()
                       { return run(multi, 5000.); });
        if (ok && multi > 1)
            ok = phase(count, "settle_multi", multi, [&]()
                       {for(int i=0;i<multi;++i)FinishPeelGesture(*g_notes[i]);return Wait(3000.); });
        if (ok && extended)
        {
            Note &note = *g_notes.front();
            auto exercise = [&](const char *name, auto action)
            {
                if (ok)
                    ok = phase(count, name, 1, action);
            };
            auto trace = [&](auto step)
            {
                for (int i = 0; i < 36; ++i)
                    if (!step(i) || !Wait(8))
                        return false;
                return true;
            };
            exercise("rotation", [&] {
                return trace([&](int i) {
                    note.angle = (i + 1) * (2 * PAPER_PI / 36);
                    return RenderNote(note);
                });
            });
            exercise("resize", [&] {
                note.resizing = true;
                const bool resized = trace([&](int i) {
                    const int size = 200 + 24 * (i < 18 ? i : 35 - i);
                    SetNoteSize(note, size, size);
                    return note.width == size && note.height == size;
                });
                note.resizing = false;
                return resized && RenderNote(note);
            });
            exercise("bend", [&] {
                PaperBending::Impulse(note.bending, 25.);
                StartBendingTimer(note);
                return Wait(2500) && !note.bendingClock;
            });
            exercise("peel_stick", [&] {
                ResetDragMotion(note);
                ApplyMovePeel(note, 80., 5.);
                FinishPeelGesture(note);
                return Wait(3000) && !note.bendingClock;
            });
            exercise("image_attach", [&] {
                // Supply decoded pixels directly. Never read the user's image directory.
                note.imagePreview = std::make_shared<PaperImage::ImageData>();
                note.imagePreview->width = note.imagePreview->height = 512;
                note.imagePreview->pixels.assign(512 * 512 * 4, 255);
                for (size_t i = 0; i < 512 * 512; ++i)
                    note.imagePreview->pixels[4 * i + 1] = static_cast<unsigned char>(i / 512);
                note.imageFile = L"synthetic.png";
                note.imagePreviewResolution = 512;
                return RenderNote(note);
            });
            exercise("image_resize", [&] {
                return trace([&](int i) {
                    const double side = 40 + 2 * i;
                    note.imageTransform = ImageGeometry::Normalize({40, 40, side, side}, PaperImage::Area(note));
                    return RenderNote(note);
                });
            });
            exercise("text_edit", [&] {
                note.editing = true;
                note.text.assign(1024, L'x');
                const bool edited = trace([&](int) {
                    note.text += L" test";
                    note.caret = note.anchor = note.text.size();
                    return RenderNote(note);
                });
                note.editing = false;
                note.imageFile.clear();
                PaperImage::ResetPreview(note);
                return edited && RenderNote(note);
            });
            exercise("sidebar", [&] {
                Sidebar::BenchmarkSlide(true);
                if (!Wait(350) || SidebarSliding()) return false;
                Sidebar::BenchmarkSlide(false);
                return Wait(350) && !SidebarSliding();
            });
            exercise("folder_store_restore", [&] { return Sidebar::BenchmarkStoreRestore(note); });
            HWND host = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"Synthetic host",
                WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                work.left + 20, work.top + 20, 600, 480, nullptr, nullptr, g_instance, nullptr);
            exercise("attachment", [&] {
                if (!host) return false;
                ShowWindow(host, SW_SHOWNOACTIVATE);
                note.floating = false;
                note.targetWindow = host;
                note.targetTid = GetWindowThreadProcessId(host, &note.targetPid);
                note.targetOffsetX = note.targetOffsetY = 180;
                WindowAttachments::Apply();
                return note.targetWindow == host && note.hwnd;
            });
            exercise("minimize_restore", [&] {
                ShowWindow(host, SW_MINIMIZE);
                WindowAttachments::Apply();
                const bool hidden = !note.hwnd;
                ShowWindow(host, SW_SHOWNOACTIVATE);
                WindowAttachments::Apply();
                return hidden && note.hwnd;
            });
            ClearWindowBinding(note);
            if (host) DestroyWindow(host);
            exercise("create_delete", [&] {
                for (int i = 0; i < 5; ++i)
                {
                    DeleteNote(g_notes.back().get());
                    if (g_notes.size() != size_t(count - 1) ||
                        !CreateNoteWindow(std::make_unique<Note>(), {work.left + 200, work.top + 200}))
                        return false;
                }
                return true;
            });
        }
        const bool completed = ok;
        const bool cleaned = phase(count, "cleanup", 0, [&]()
                                   {clear();return Wait(250.); });
        ok = completed && cleaned;
    }
    clear();
    if (extended) Sidebar::Stop();
    enabled = false;

    ShutdownRenderScheduler();
    if (g_rotateCursor)
    {
        DestroyCursor(g_rotateCursor);
        g_rotateCursor = nullptr;
    }
    return ok && out ? 0 : 4;
}

// --------------------------------------------------
// Interactive drag and resize timing for one synthetic note. Never opens the
// production workspace. Drag pacing also lands in outputs/frame_pacing.csv.
int RunInteractionBenchmark()
{
    using namespace PaperBenchmark;
    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);
    std::ofstream out(std::filesystem::path(L"outputs/interaction_benchmark.csv"), std::ios::trunc);
    if (!out)
        return 2;
    out << "phase,frames,fps,render_mean_ms,render_p95_ms,render_max_ms,surface_allocations,p50_ms,p99_ms,cpu_machine_pct,working_mib,private_mib,local_mib,nonlocal_mib,uploads,readbacks,failures,presentations,draw_calls,render_meshes,shadow_rebuilds,composition_commits,blocking_wait_ms,copied_pixels\n";
    g_clickThrough = true;
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0))
        return 3;
    const bool five = _wgetenv(L"PAPERMESS_FIVE") != nullptr;
    const int count = five ? 5 : 1;
    std::array<RECT, 5> origins{};
    for (int i = 0; i < count; ++i)
    {
        auto n = std::make_unique<Note>();
        n->text = L"PaperMess interaction benchmark\nDrag and resize";
        n->width = n->height = five ? 280 : 600;
        POINT center{(work.left + work.right) / 2 + (five ? (i - 2) * 140 : 0),
                     (work.top + work.bottom) / 2};
        if (!CreateNoteWindow(std::move(n), center))
            return 3;
    }
    Note &note = *g_notes[0];
    if (!Wait(500))
        return 3;
    auto pumpFor = [](double ms)
    {
        const auto until = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double, std::milli>(ms));
        do
        {
            if (!Pump())
                return false;
            MsgWaitForMultipleObjectsEx(0, nullptr, 1, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        } while (Clock::now() < until);
        return true;
    };
    auto run = [&](const char *name, double duration, auto &&step)
    {
        enabled = true;
        for (auto &s : stats)
            s.Reset();
        const auto start = Clock::now();
        const auto initial = SharedGpu::GetStats();
        const auto resources = Sample();
        double elapsed = 0.;
        while ((elapsed = Millis(Clock::now() - start)) < duration)
        {
            step(elapsed);
            if (!pumpFor(8.))
                return false;
        }
        const auto &render = stats[static_cast<size_t>(Kind::Render)];
        const double seconds = Millis(Clock::now() - start) / 1000.;
        const auto after = Sample();
        const auto gpu = SharedGpu::GetStats();
        const auto memory = SharedGpu::QueryMemory();
        out << name << ',' << render.count << ',' << double(render.count) / seconds << ','
            << render.Mean() << ',' << render.P95() << ',' << render.maximum << ',' << gpu.surfaces - initial.surfaces
            << ',' << render.Percentile(50) << ',' << render.Percentile(99)
            << ',' << (after.valid && resources.valid ? std::to_string((after.cpuMs - resources.cpuMs) /
                (10. * seconds * GetActiveProcessorCount(ALL_PROCESSOR_GROUPS))) : "N/A")
            << ',' << after.workingMiB << ',' << after.privateMiB
            << ',' << (memory.localValid ? std::to_string(memory.localUsage / 1048576.) : "N/A")
            << ',' << (memory.nonLocalValid ? std::to_string(memory.nonLocalUsage / 1048576.) : "N/A")
            << ',' << gpu.uploads - initial.uploads << ',' << gpu.readbacks - initial.readbacks
            << ',' << gpu.failures - initial.failures << ',' << gpu.presentations - initial.presentations
            << ',' << gpu.draws - initial.draws << ',' << gpu.meshes - initial.meshes
            << ',' << gpu.shadows - initial.shadows << ',' << gpu.commits - initial.commits
            << ',' << (gpu.waitMicros - initial.waitMicros) / 1000. << ',' << gpu.copiedPixels - initial.copiedPixels << '\n';
        enabled = false;
        return true;
    };

    for (int i = 0; i < count; ++i)
    {
        GetWindowRect(g_notes[i]->hwnd, &origins[i]);
        ResetDragMotion(*g_notes[i]);
    }
    bool ok = run(five ? "drag_five" : "drag", five ? 12000. : 5000., [&](double t)
    {
        for (int i = 0; i < count; ++i)
        {
            auto &moving = *g_notes[i];
            RECT previous{};
            GetWindowRect(moving.hwnd, &previous);
            const int x = origins[i].left + int(std::lround(220. * std::sin(t * .005 + i)));
            const int y = origins[i].top + int(std::lround(90. * std::sin(t * .0037 + i)));
            SetWindowPos(moving.hwnd, HWND_TOPMOST, x, y, 0, 0,
                         SWP_NOSIZE | SWP_NOACTIVATE | (five ? SWP_NOZORDER : 0));
            ApplyMovePeel(moving, double(x) - previous.left, double(y) - previous.top);
        }
    });
    for (auto &item : g_notes)
        FinishPeelGesture(*item);
    ok = ok && pumpFor(3000.);
    ShutdownRenderScheduler();

    if (!five)
    {
        note.resizing = true;
        ok = ok && run("resize", 5000., [&](double t) {
            SetNoteSize(note, 600 + int(std::lround(220. * std::sin(t * .004))),
                        600 + int(std::lround(180. * std::sin(t * .0029))));
        });
        note.resizing = false;
        RenderNote(note);
    }

    for (auto &item : g_notes)
        if (IsWindow(item->hwnd))
            DestroyWindow(item->hwnd);
    g_notes.clear();
    ShutdownRenderScheduler();
    return ok && out ? 0 : 4;
}

// --------------------------------------------------
int RunSchedulerTest()
{
    using namespace PaperBenchmark;
    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);
    if (ec)
        return 2;
    std::ofstream out(std::filesystem::path(L"outputs/render_scheduler_test.csv"), std::ios::trunc);
    if (!out)
        return 2;
    out << "test,pending,running,frames,coalesced,status\n";
    bool all = true;
    g_clickThrough = true;
    RECT r{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &r, 0))
        return 3;
    auto check = [&](const char *name, bool ok)
    {out<<name<<','<<RenderSchedulerPending()<<','<<RenderSchedulerRunning()<<','<<RenderSchedulerFrames()<<','<<RenderSchedulerCoalesced()<<','<<(ok?"ok":"failed")<<'\n';out.flush();all=all&&ok; };
    for (int i = 0; i < 5; ++i)
    {
        auto n = std::make_unique<Note>();
        n->text = L"Scheduler " + std::to_wstring(i);
        if (!CreateNoteWindow(std::move(n), POINT{r.left + 200 + i * 25, r.top + 200}))
            return 3;
    }
    {
        // Drive the real window procedure without changing the desktop cursor.
        auto &n = *g_notes.front();
        const HWND hwnd = n.hwnd;
        std::ofstream trace("outputs/input_queue_metrics.csv");
        trace << "simulated_hz,events,overwrites,peak,latest_ok\n";
        for (int hz : {125, 500, 1000})
        {
            SetCapture(hwnd);
            n.rotating = true;
            int overwritten = 0;
            const int events = hz / 60;
            POINT origin{};
            ClientToScreen(hwnd, &origin);
            for (int i = 1; i <= events; ++i)
            {
                overwritten += n.pendingMove.has_value();
                SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(i, 40));
            }
            const bool latest = n.pendingMove && n.pendingMove->screen.x == origin.x + events &&
                                n.pendingMove->screen.y == origin.y + 40 && n.pendingMove->micros;
            trace << hz << ',' << events << ',' << overwritten << ',' << n.pendingMove.has_value() << ',' << latest << '\n';
            check("latest_move", latest && overwritten == events - 1);
            ReleaseCapture();
            check("lost_capture", !n.pendingMove && !n.rotating);
        }
        SetCapture(hwnd);
        n.rotating = true;
        n.rotationStart = n.cursorStart = 0;
        SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(20, 40));
        RECT bounds{};
        GetClientRect(hwnd, &bounds);
        SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(bounds.right / 2, bounds.bottom / 2 + 50));
        check("up_flush", !n.pendingMove && !n.rotating && std::abs(n.angle - PAPER_PI / 2) < 0.001);
        Wait(200);
    }
    {
        auto &n = *g_notes.front();
        RECT r{};
        GetWindowRect(n.hwnd, &r);
        const auto beforeMove = SharedGpu::GetStats();
        const bool moved = SetWindowPos(n.hwnd, nullptr, r.left + 5, r.top + 2, 0, 0,
                                        SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE);
        const auto afterMove = SharedGpu::GetStats();
        check("translation_reuses_surface", moved && beforeMove.frames == afterMove.frames &&
              beforeMove.uploads == afterMove.uploads && beforeMove.presentations == afterMove.presentations);
        const auto key = ShadowKeyFor(n, CanvasFor(n));
        n.angle += 0.1;
        check("rotation_invalidates_shadow", !(key == ShadowKeyFor(n, CanvasFor(n))));
        n.angle -= 0.1;
    }
    {
        auto &n = *g_notes.front();
        const int w = n.width, h = n.height;
        n.resizing = true;
        SetNoteSize(n, 624, 624);
        const auto peak = SharedGpu::GetStats();
        for (int i = 0; i < 3; ++i)
        {
            SetNoteSize(n, 192, 192);
            SetNoteSize(n, 624, 624);
        }
        const auto end = SharedGpu::GetStats();
        check("resize_keeps_capacity", end.surfaces == peak.surfaces &&
              end.presentations == peak.presentations + 6 && end.failures == peak.failures);
        n.resizing = false;
        SetNoteSize(n, w, h);
        check("resize_releases_capacity", SharedGpu::GetStats().surfaces == end.surfaces + 2);
    }
    check("initial_idle", !RenderSchedulerRunning() && RenderSchedulerPending() == 0);
    auto before = RenderSchedulerFrames();
    auto duplicates = RenderSchedulerCoalesced();
    for (int k = 0; k < 20; ++k)
        for (auto &n : g_notes)
            QueueAnimationRender(*n);
    check("coalesce", RenderSchedulerRunning() && RenderSchedulerPending() == 5 && RenderSchedulerCoalesced() - duplicates == 95);
    const auto queuedStart = SharedGpu::GetStats();
    check("drain", Wait(2500) && RenderSchedulerPending() == 0 && !RenderSchedulerRunning() && RenderSchedulerFrames() - before == 5);
    const auto drained = SharedGpu::GetStats();
    if (queuedStart.pins == 5 && !_wgetenv(L"PAPERMESS_SYNC_COMMIT"))
        check("five_note_batch", drained.presentations == queuedStart.presentations + 5 &&
              drained.commits > queuedStart.commits && drained.commits < queuedStart.commits + 5);
    before = RenderSchedulerFrames();
    for (auto &n : g_notes)
    {
        PaperBending::Cycle(n->bending);
        StartBendingTimer(*n);
    }
    check("physics_armed", RenderSchedulerRunning());
    const auto deadline = Clock::now() + std::chrono::seconds(10);
    bool settled = true;
    while (RenderSchedulerRunning() && Clock::now() < deadline)
    {
        if (!Wait(50))
        {
            settled = false;
            break;
        }
    }
    for (auto &n : g_notes)
        settled = settled && !PaperPeel::NeedsTick(n->peel, n->bending) && !n->bendingClock;
    check("physics_settled", settled && RenderSchedulerFrames() > before && RenderSchedulerPending() == 0 && !RenderSchedulerRunning());
    {
        // Live resize is sampled by the frame clock, not by window messages.
        // Offsetting resizeStart from the real cursor simulates a held drag
        // without moving the user's mouse.
        Note &n = *g_notes[0];
        POINT cursor{};
        GetCursorPos(&cursor);
        n.angle = 0.;
        n.resizeGrip = PaperInteraction::Grip::ResizeRight;
        n.resizeStartWidth = n.width;
        n.resizeStartHeight = n.height;
        n.resizeStart = {cursor.x - 120, cursor.y};
        const int startWidth = n.width;
        n.resizing = true;
        StartResizePacing(n);
        const bool armed = n.resizeTimerActive && RenderSchedulerRunning();
        const bool grew = Wait(200) && n.width > startWidth;
        n.resizing = false;
        StopResizePacing(n);
        check("resize_paced_by_frame_clock", armed && grew && !RenderSchedulerRunning());
    }
    {
        auto &settling = *g_notes[0];
        auto &clicked = *g_notes[1];
        settling.floating = clicked.floating = false;
        BringNoteToFront(settling);
        PaperBending::Impulse(settling.bending, 20.);
        StartBendingTimer(settling);
        BringNoteToFront(clicked);
        auto clickedAbove = [&] {
            std::vector<Note *> order;
            return OrderedNotes(order) &&
                   std::find(order.begin(), order.end(), &clicked) >
                       std::find(order.begin(), order.end(), &settling) &&
                   GetWindow(clicked.hwnd, GW_HWNDNEXT) == clicked.shadow;
        };
        DesktopLayers::Apply();
        check("click_above_settling_note", settling.bendingClock && clickedAbove());
        const bool rested = Wait(2500) && !settling.bendingClock;
        DesktopLayers::Apply();
        check("click_order_after_settle", rested && clickedAbove());
    }
    for (auto &n : g_notes)
    {
        QueueAnimationRender(*n);
        PaperBending::Impulse(n->bending, 20.);
        StartBendingTimer(*n);
    }
    bool detached = true;
    for (auto &n : g_notes)
        detached = DetachNoteView(*n) && detached;
    check("detach_cancels", detached && RenderSchedulerPending() == 0 && !RenderSchedulerRunning());
    before = RenderSchedulerFrames();
    check("idle_no_frames", Wait(150) && RenderSchedulerFrames() == before);
    g_notes.clear();
    ShutdownRenderScheduler();
    return all && out ? 0 : 4;
}

int RunInteractionPolishTest()
{
    using namespace PaperPersistence;
    using namespace PaperBenchmark;
    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);
    if (ec)
        return 2;
    std::ofstream out(std::filesystem::path(L"outputs/interaction_polish_test.csv"), std::ios::trunc);
    if (!out)
        return 2;
    out << "test,status,detail\n";
    bool all = true;
    auto check = [&](const char *name, bool ok, const std::string &detail = "")
    {out<<name<<','<<(ok?"ok":"failed")<<','<<detail<<'\n';out.flush();all=all&&ok; };
    check("sort_fields", Sidebar::TestNoteSorting());
    const unsigned drawer = Sidebar::TestDrawerPolish();
    check("blank_sort_and_inbox_menu", (drawer & 1) != 0);
    check("drawer_click_and_drag_thresholds", (drawer & 2) != 0);
    check("drawer_and_format_hit_geometry", (drawer & 4) != 0);
    check("drawer_slide_open_close", (drawer & 8) != 0);
    check("drawer_collision_only_slide_reveal", (drawer & 16) != 0);
    check("drawer_blank_drop_geometry", (drawer & 32) != 0);
    check("drawer_blank_store_lifecycle", (drawer & 64) != 0);
    check("drawer_drag_away_retracts_without_store", (drawer & 128) != 0);
    check("drawer_direct_folder_keeps_open", (drawer & 256) != 0);
    check("drawer_dragged_note_above_drawer", (drawer & 512) != 0);
    check("drawer_uniform_green_drop_surface", (drawer & 1024) != 0);
    check("drawer_row_drag_threshold_inside", (drawer & 2048) != 0);
    check("drawer_extract_paper_inside_and_return", (drawer & 4096) != 0);
    check("folder_doubleclick_partial_rename", (drawer & 8192) != 0);
    check("note_doubleclick_partial_rename", (drawer & 16384) != 0);
    check("rename_empty_and_escape_preserve", (drawer & 32768) != 0);
    check("acrylic_panel_alpha_and_opaque_fallback", (drawer & 65536) != 0);
    check("acrylic_sidebar_alpha_and_opaque_grip", (drawer & 131072) != 0);
    check("acrylic_menu_commands_and_submenu", (drawer & 262144) != 0);
    Note fresh;
    PaperBending::State styles;
    styles.rest = fresh.restCurvature;
    PaperBending::Snap(styles);
    bool defaultStyle = styles.rest == PaperBending::STYLE_TWO && PaperBending::Curved(styles);
    PaperBending::Cycle(styles);
    defaultStyle = defaultStyle && styles.rest == PaperBending::MAX_ANGLE;
    PaperBending::Cycle(styles);
    defaultStyle = defaultStyle && styles.rest == 0.;
    PaperBending::Cycle(styles);
    check("default_style_two_and_cycle", defaultStyle && styles.rest == PaperBending::STYLE_TWO);
    Note n;
    n.fontIndex = 1;
    n.fontWeight = 400;
    n.text = L"Alpha\nBeta\nGamma";
    RichText::Sync(n);
    n.anchor = 0;
    n.caret = 5;
    RichText::ToggleBold(n);
    check("bold_selection", n.richStyles[0].weight == 700 && n.richStyles[5].weight == 400);
    RichText::ToggleBold(n);
    check("regular_selection", n.richStyles[0].weight == 400);
    RichText::CycleDecoration(n);
    check("underline", n.richStyles[0].decoration == 1 && n.richStyles[5].decoration == 0);
    RichText::CycleDecoration(n);
    check("strike", n.richStyles[0].decoration == 2);
    RichText::CycleDecoration(n);
    check("decoration_reset", n.richStyles[0].decoration == 0);
    n.anchor = n.caret = n.text.size();
    RichText::ToggleBold(n);
    RichText::Replace(n, L"!");
    check("typing_style", n.richStyles.back().weight == 700 && n.richStyles[0].weight == 400);
    RichText::ResetCaretIntent(n);
    n.anchor = n.caret = 2;
    const auto down = RichText::VerticalCaret(n, 1);
    n.caret = down;
    const auto up = RichText::VerticalCaret(n, -1);
    check("vertical_paragraph", down >= 6 && down <= 10 && up <= 5);
    n.width = 144;
    n.text = L"one two three four five six seven eight nine ten";
    n.richStyles.clear();
    n.paragraphStyles.clear();
    RichText::Sync(n);
    n.anchor = n.caret = 0;
    RichText::ResetCaretIntent(n);
    const auto wrap = RichText::VerticalCaret(n, 1);
    check("vertical_wrapped", wrap > 0 && wrap < n.text.size());
    Workspace ws;
    Record record;
    record.text = u"xy";
    record.styles = {{16, 0, 0, 400, 1}, {16, 0, 0, 700, 2}};
    record.paragraphs = {0, 0, 0};
    record.modified = 123456789;
    record.base.decoration = 1;
    ws.push_back(record);
    Bytes bytes;
    Workspace decoded;
    check("schema6_roundtrip", Encode(ws, bytes) && Decode(bytes, decoded) && decoded.size() == 1 && decoded[0] == record);
    Bytes legacy{'P', 'M', 'S', 'W'};
    Put32(legacy, 5);
    Put32(legacy, 1);
    Put32(legacy, 1);
    Put32(legacy, 5);
    for (char16_t c : std::u16string(u"Inbox"))
    {
        legacy.push_back(uint8_t(c));
        legacy.push_back(uint8_t(c >> 8));
    }
    for (uint32_t value : {0u, 1u, 0u, 0u, 0u, 0u, 280u, 280u, 0u, 0u, 0u, 16u, 0u, 0u, 600u})
        Put32(legacy, value);
    Put64(legacy, 0);
    Put64(legacy, 0);
    Put32(legacy, 1);
    legacy.push_back('A');
    legacy.push_back(0);
    for (uint32_t value : {16u, 0u, 0u, 700u, 0u, 0u})
        Put32(legacy, value);
    Put32(legacy, Hash(legacy.data(), legacy.size()));
    Workspace old;
    check("schema5_migration", Decode(legacy, old) && old.size() == 1 && old[0].text == u"A" && old[0].styles[0].weight == 700 && old[0].styles[0].decoration == 0 && old[0].modified == 0);
    Note placement;
    POINT center{600, 600};
    RECT host{100, 100, 500, 500};
    bool fit = WindowAttachments::FitCreationCenter(placement, host, POINT{400, 400}, center) && center.x == 360 && center.y == 360;
    RECT smallHostRect{0, 0, 100, 100};
    fit = fit && !WindowAttachments::FitCreationCenter(placement, smallHostRect, POINT{10, 10}, center);
    check("host_anchor_geometry", fit);
    // CPU-only timing on the same 624 px geometry. No reduction in mesh or texture size.
    constexpr int size = 624, canvas = 980, margin = 12;
    PaperBending::State bend;
    bend.rest = .75;
    PaperBending::Snap(bend);
    const auto mesh = PaperMesh::Build(size, size, margin, bend, .17, canvas);
    std::vector<uint32_t> source(size_t(size) * size, 0xffbfd8f0u);
    const auto t0 = Clock::now();
    auto full = PaperMesh::RasterPaper(mesh, source.data(), size, size, margin, canvas, true);
    const auto t1 = Clock::now();
    auto fast = PaperMesh::RasterPaper(mesh, source.data(), size, size, margin, canvas, false);
    const auto t2 = Clock::now();
    size_t interior = 0;
    for (size_t i = 0; i < fast.size(); ++i)
        if ((fast[i] >> 24) == 255 && (full[i] >> 24) == 255)
            ++interior;
    check("large_raster", mesh.triangles.size() == size_t(PaperMesh::COLS * PaperMesh::ROWS * 2) && full.size() == fast.size() && interior > 100000, "full_ms=" + std::to_string(Millis(t1 - t0)) + ";preview_ms=" + std::to_string(Millis(t2 - t1)));
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0))
        return 3;
    g_clickThrough = true;
    auto large = std::make_unique<Note>();
    large->width = large->height = 624;
    large->text = L"Preview lifecycle";
    if (!CreateNoteWindow(std::move(large), POINT{(work.left + work.right) / 2, (work.top + work.bottom) / 2}))
        return 3;
    auto &view = *g_notes.back();
    check("default_style_attached", view.bending.rest == PaperBending::STYLE_TWO && PaperBending::Curved(view.bending));
    const bool gpuActive = SharedGpu::GetStats().frames > 0 && SharedGpu::Available();
    const auto gpuBefore = SharedGpu::GetStats().frames;
    PaperBending::Cycle(view.bending);
    StartBendingTimer(view);
    bool seen = false;
    auto deadline = Clock::now() + std::chrono::seconds(12);
    // Observe each dispatch: Wait/Pump may drain the entire animation in one call.
    while (RenderSchedulerRunning() && Clock::now() < deadline)
    {
        MSG msg{};
        if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
                break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            seen = seen || view.previewFrame;
        }
        else
            MsgWaitForMultipleObjectsEx(0, nullptr, 5, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
    const bool qualityOK = gpuActive ? (!seen && SharedGpu::GetStats().frames > gpuBefore) : seen;
    check("large_preview_restores", qualityOK && !view.previewFrame && !RenderSchedulerRunning() && !view.bendingClock,
          "gpu=" + std::to_string(gpuActive) + ";cpu_preview=" + std::to_string(seen) + ";running=" + std::to_string(RenderSchedulerRunning()));
    check("cleanup", DetachNoteView(view) && !view.hwnd && !view.shadow && !RenderSchedulerRunning());
    g_notes.clear();
    ShutdownRenderScheduler();
    return all && out ? 0 : 4;
}

int RunGpuRenderTest()
{
    using namespace PaperBenchmark;
    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);
    std::ofstream out(std::filesystem::path(L"outputs/shared_gpu_render_test.csv"), std::ios::trunc);
    if (ec || !out)
        return 2;
    out << "test,status,detail\n";
    bool all = true;
    auto check = [&](const char *name, bool ok, const std::string &detail = "")
    {out<<name<<','<<(ok?"ok":"failed")<<','<<detail<<'\n';out.flush();all=all&&ok; };
    bool identical = true;
    for (const auto &color : PALETTE)
        for (int size : {144, 280, 624})
        {
            std::vector<uint32_t> row(size);
            for (int y = 0; y < size; ++y)
            {
                PaperMaterial::SurfaceRow(color.body, row.data(), y, size, size, MARGIN);
                for (int x = 0; x < size; ++x)
                    identical &= row[x] == PaperMaterial::SurfacePixel(color.body, x, y, size, size, MARGIN);
            }
        }
    check("material_row_parity", identical);
    check("hardware_device", SharedGpu::Available());
    if (!all)
        return 4; // A CPU-only run cannot certify this milestone.
    Note n;
    n.width = n.height = 624;
    n.text = L"PaperMess GPU\nCurved paper and text";
    n.angle = .31;
    n.bending.rest = .75;
    PaperBending::Snap(n.bending);
    const int canvas = CanvasFor(n);
    HDC dc = GetDC(nullptr);
    std::vector<uint32_t> source;
    bool rich = false;
    const bool built = dc && BuildPaperTexture(n, dc, source, rich);
    if (dc)
        ReleaseDC(nullptr, dc);
    if (!built || !rich)
        return 3;
    std::vector<uint32_t> paper, shadow;
    const auto mesh = PaperMesh::Build(n.width, n.height, MARGIN, n.bending, n.angle, canvas);
    auto cpuPaper = PaperMesh::RasterPaper(mesh, source.data(), n.width, n.height, MARGIN, canvas, true);
    auto cpuShadow = PaperMesh::RasterShadow(mesh, canvas);
    if (_wgetenv(L"PAPERMESS_PROFILE_GPU"))
    {
        check("gpu_pass_timestamps", SharedGpu::ProfilePasses(n, source.data(), canvas));
        check("dirty_region_pixel_parity", SharedGpu::VerifyDirtyRegions(n, source.data(), canvas));
    }
    const bool captured = SharedGpu::Capture(n, source.data(), canvas, false, paper, shadow);
    check("curved_frame", captured && paper.size() == cpuPaper.size() && shadow.size() == cpuShadow.size());
    if (!all)
        return 4;
    auto diff = [](const auto &a, const auto &b)
    {
        double sum = 0;
        int maxError = 0;
        size_t large = 0;
        for (size_t i = 0; i < a.size(); ++i)
        {
            int high = 0;
            for (int shift = 0; shift < 32; shift += 8)
            {
                int delta = std::abs(int((a[i] >> shift) & 255) - int((b[i] >> shift) & 255));
                sum += delta;
                high = std::max(high, delta);
            }
            maxError = std::max(maxError, high);
            large += high > 12;
        }
        return std::array<double, 3>{sum / (4 * a.size()), double(maxError), double(large) / a.size()};
    };
    const auto colorDiff = diff(cpuPaper, paper), shadowDiff = diff(cpuShadow, shadow);
    auto details = [](const auto &v)
    { return "mean_channel_error=" + std::to_string(v[0]) + ";max=" + std::to_string(v[1]) + ";fraction_gt12=" + std::to_string(v[2]); };
    check("curved_color_parity", colorDiff[0] < .7 && colorDiff[2] < .003, details(colorDiff));
    check("curved_shadow_parity", shadowDiff[0] < .15 && shadowDiff[1] <= 4, details(shadowDiff));
    size_t opaque = 0, transparent = 0;
    bool premult = true;
    for (auto pixel : paper)
    {
        const unsigned a = pixel >> 24;
        opaque += a == 255;
        transparent += a == 0;
        for (int shift = 0; shift < 24; shift += 8)
            premult = premult && ((pixel >> shift) & 255) <= a;
    }
    check("premultiplied_alpha_and_transparent_margin", premult && opaque > 200000 && transparent > 100000 && paper.front() == 0 && shadow.front() == 0);
    auto before = SharedGpu::GetStats();
    n.angle = .22;
    check("gpu_texture_reused", SharedGpu::Capture(n, source.data(), canvas, true, paper, shadow) &&
                                    SharedGpu::GetStats().uploads == before.uploads && SharedGpu::GetStats().hits == before.hits + 1);
    n.bending = {};
    n.angle = .27;
    check("flat_frame", SharedGpu::Capture(n, source.data(), canvas, true, paper, shadow));
    PaperRotation::Rotate(source.data(), n.width, n.height, cpuPaper.data(), n.angle, canvas);
    const auto flatDiff = diff(cpuPaper, paper);
    check("flat_color_parity", flatDiff[0] < .5 && flatDiff[2] < .003, details(flatDiff));
    const double center = (canvas - 1) * .5, halfW = (n.width - MARGIN * 2) * .5, halfH = (n.height - MARGIN * 2) * .5;
    const double c = std::cos(n.angle), s = std::sin(n.angle);
    for (int y = 0; y < canvas; ++y)
        for (int x = 0; x < canvas; ++x)
        {
            const double dx = x - center - PaperMaterial::SHADOW_OFFSET_X, dy = y - center - PaperMaterial::SHADOW_OFFSET_Y;
            const double u = c * dx + s * dy, v = -s * dx + c * dy;
            const double distance = PaperMaterial::BoxDistance(u, v, halfW, halfH);
            const double depth = std::clamp((v + halfH) / (2 * halfH), 0., 1.);
            const double a = (1 - PaperMaterial::SmoothStep(0, PaperMaterial::SHADOW_RADIUS, distance)) * PaperMaterial::SHADOW_OPACITY * (.75 + .25 * depth);
            cpuShadow[size_t(y) * canvas + x] = uint32_t(std::lround(a * 255)) << 24;
        }
    const auto flatShadowDiff = diff(cpuShadow, shadow);
    check("flat_shadow_parity", flatShadowDiff[0] < .05 && flatShadowDiff[1] <= 1, details(flatShadowDiff));
    // Time identical geometry + shadow, including readback on GPU. No reduced quality.
    n.bending.rest = .75;
    PaperBending::Snap(n.bending);
    Stats cpu, gpu;
    cpu.Reset();
    gpu.Reset();
    constexpr int frames = 12;
    bool perfOK = true;
    for (int i = 0; i < frames; ++i)
    {
        n.angle = .17 + i * .012;
        auto start = Clock::now();
        auto m = PaperMesh::Build(n.width, n.height, MARGIN, n.bending, n.angle, canvas);
        cpuPaper = PaperMesh::RasterPaper(m, source.data(), n.width, n.height, MARGIN, canvas, true);
        cpuShadow = PaperMesh::RasterShadow(m, canvas);
        cpu.Add(Millis(Clock::now() - start));
        start = Clock::now();
        perfOK = SharedGpu::Capture(n, source.data(), canvas, true, paper, shadow) && perfOK;
        gpu.Add(Millis(Clock::now() - start));
    }
    check("timed_full_quality_624", perfOK && gpu.count == frames,
          "cpu_mean_ms=" + std::to_string(cpu.Mean()) + ";gpu_readback_mean_ms=" + std::to_string(gpu.Mean()) +
              ";cpu_p95_ms=" + std::to_string(cpu.P95()) + ";gpu_p95_ms=" + std::to_string(gpu.P95()));
    // Verify owner isolation, changed texture upload, LRU cap and release.
    Note second;
    second.width = n.width;
    second.height = n.height;
    second.bending = n.bending;
    std::vector<uint32_t> red(source.size(), 0xffd04422u), blue(source.size(), 0xff3377eeu);
    before = SharedGpu::GetStats();
    bool isolation = SharedGpu::Capture(second, red.data(), canvas, false, paper, shadow);
    auto pixel = paper[size_t(canvas / 2) * canvas + canvas / 2];
    isolation = isolation && ((pixel >> 16) & 255) > (pixel & 255);
    isolation = isolation && SharedGpu::Capture(second, blue.data(), canvas, false, paper, shadow);
    pixel = paper[size_t(canvas / 2) * canvas + canvas / 2];
    isolation = isolation && (pixel & 255) > ((pixel >> 16) & 255);
    isolation = isolation && SharedGpu::Capture(n, source.data(), canvas, true, paper, shadow);
    check("owner_isolation_and_upload", isolation && SharedGpu::GetStats().uploads == before.uploads + 2 &&
                                            SharedGpu::GetStats().hits == before.hits + 1 && SharedGpu::GetStats().devices == 1);
    std::array<Note, 10> extras;
    std::vector<uint32_t> tile(144 * 144, 0xffe1f43bu);
    bool bounded = true;
    for (auto &other : extras)
    {
        other.width = other.height = 144;
        bounded = SharedGpu::Capture(other, tile.data(), CanvasFor(other), false, paper, shadow) && bounded;
        bounded = bounded && SharedGpu::GetStats().textures <= 8;
    }
    check("bounded_gpu_lru", bounded && SharedGpu::GetStats().textures == 8);
    for (auto &other : extras)
        SharedGpu::Forget(&other);
    SharedGpu::Forget(&n);
    SharedGpu::Forget(&second);
    check("release_note_textures", SharedGpu::GetStats().textures == 0 && SharedGpu::GetStats().devices == 1);
    // Actual per-window presentation and optional CPU backend, no real workspace.
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    auto live = std::make_unique<Note>();
    g_clickThrough = true;
    live->text = L"GPU window";
    before = SharedGpu::GetStats();
    const bool attached = CreateNoteWindow(std::move(live), POINT{work.left + 200, work.top + 200});
    check("composition_window_gpu_path", attached && SharedGpu::GetStats().presentations > before.presentations &&
                                             SharedGpu::GetStats().readbacks == before.readbacks && SharedGpu::GetStats().pins == 1 &&
                                             !g_notes.empty() && g_notes.back()->shadowReady && !g_notes.back()->previewFrame);
    if (attached)
    {
        auto &first = *g_notes.back();
        g_clickThrough = false;
        auto another = std::make_unique<Note>();
        another->colorIndex = 1;
        const bool attachedSecond = CreateNoteWindow(std::move(another), POINT{work.left + 680, work.top + 240});
        check("independent_pin_surfaces", attachedSecond && SharedGpu::GetStats().pins == 2 &&
                                              SharedGpu::GetStats().devices == 1 && SharedGpu::GetStats().readbacks == before.readbacks);
        if (attachedSecond)
        {
            auto &secondView = *g_notes.back();
            RECT rect{};
            GetWindowRect(secondView.hwnd, &rect);
            POINT inside{(rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2};
            POINT outside{rect.left + 1, rect.top + 1};
            check("composition_input_region", WindowFromPoint(inside) == secondView.hwnd &&
                                                  WindowFromPoint(outside) != secondView.hwnd && WindowFromPoint(outside) != secondView.shadow);
            // Both single-HWND candidates inherit the paper region. Check
            // whether it includes the full extent of the rendered shadow.
            HRGN clip = CreateRectRgn(0, 0, 0, 0);
            RECT box{};
            const bool region = clip && GetWindowRgn(secondView.hwnd, clip) > NULLREGION &&
                                GetRgnBox(clip, &box) > NULLREGION;
            if (clip) DeleteObject(clip);
            const int canvasSize = rect.right - rect.left;
            const auto shape = PaperMesh::Build(secondView.width, secondView.height, MARGIN,
                                                secondView.bending, secondView.angle, canvasSize);
            const auto mask = PaperMesh::RasterShadow(shape, canvasSize);
            size_t clipped = 0;
            for (int y = 0; y < canvasSize; ++y)
                for (int x = 0; x < canvasSize; ++x)
                    if ((mask[size_t(y) * canvasSize + x] >> 24) && !PtInRect(&box, POINT{x, y}))
                        ++clipped;
            check("single_hwnd_region_probe", region && clipped > 0,
                  "shadow_pixels_outside_region_bounds=" + std::to_string(clipped));
            // Screen probe confirms actual compositor content, not only successful HRESULTs.
            // This is a diagnostic-only CPU screen sample, not a production readback.
            DwmFlush();
            Sleep(100);
            HDC desktop = GetDC(nullptr);
            COLORREF observed = desktop ? GetPixel(desktop, inside.x, inside.y) : CLR_INVALID;
            if (desktop)
                ReleaseDC(nullptr, desktop);
            const auto expected = PALETTE[secondView.colorIndex].body;
            check("composition_visible_paper", observed != CLR_INVALID && std::abs(int(GetRValue(observed)) - int((expected >> 16) & 255)) < 24 && std::abs(int(GetGValue(observed)) - int((expected >> 8) & 255)) < 24 && std::abs(int(GetBValue(observed)) - int(expected & 255)) < 24,
                  "observed=" + std::to_string(observed));
            const auto prior = SharedGpu::GetStats();
            secondView.angle = .24;
            check("independent_pin_rotation", RenderNote(secondView) && SharedGpu::GetStats().presentations == prior.presentations + 1 &&
                                                  SharedGpu::GetStats().readbacks == prior.readbacks && SharedGpu::GetStats().pins == 2);
            if (!_wgetenv(L"PAPERMESS_LEGACY_BACKEND"))
            {
                const auto startStats = SharedGpu::GetStats();
                HWND backdrop = CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP|SS_WHITERECT, work.left+360,work.top+0,640,560,nullptr,nullptr,g_instance,nullptr);
                if (!backdrop) { check("native_backdrop",false); } else ShowWindow(backdrop,SW_SHOWNOACTIVATE); SetWindowPos(backdrop,secondView.shadow,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE); UpdateWindow(backdrop); DwmFlush();
                bool ok = true;
                int black = 0, sampled = 0, native = 0;
                std::ofstream frames("outputs/native_motion_frames.csv");
                frames << "frame,angle,width,height,black_samples,native_style,render_ok\n";
                for (int i=0;i<120;++i)
                {
                    MSG message{}; while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){ if(message.message==WM_QUIT){ok=false;break;} TranslateMessage(&message); DispatchMessageW(&message); }
                    if(!ok || !IsWindow(secondView.hwnd)) break;
                    secondView.angle = i * 6.28318530718 / 120;
                    secondView.width = 180 + (i % 30)*4;
                    secondView.height = 160 + (i % 24)*4;
                    secondView.resizing = i < 119;
                    bool rendered = RenderNote(secondView);
                    DwmFlush();
                    RECT r{}; GetWindowRect(secondView.hwnd,&r);
                    int style = (GetWindowLongPtrW(secondView.hwnd,GWL_EXSTYLE)&WS_EX_NOREDIRECTIONBITMAP)!=0;
                    native += style;
                    auto mesh = PaperMesh::Build(secondView.width,secondView.height,MARGIN,secondView.bending,secondView.angle,r.right-r.left);
                    HDC screen = GetDC(nullptr);
                    int bad=0;
                    if(screen){
                        for(const auto &v:mesh.vertices){
                            int x=int(v.screen.x),y=int(v.screen.y);
                            COLORREF p=GetPixel(screen,r.left+x,r.top+y);
                            if(p!=CLR_INVALID){++sampled;if(GetRValue(p)<12&&GetGValue(p)<12&&GetBValue(p)<12)++bad;}
                        }
                        ReleaseDC(nullptr,screen);
                    }
                    black+=bad; ok=ok&&rendered&&style;
                    frames<<i<<','<<secondView.angle<<','<<secondView.width<<','<<secondView.height<<','<<bad<<','<<style<<','<<rendered<<'\n';
                }
                check("native_motion_presentation",ok && SharedGpu::GetStats().presentations==startStats.presentations+120 && SharedGpu::GetStats().readbacks==startStats.readbacks,
                      "presentations="+std::to_string(SharedGpu::GetStats().presentations-startStats.presentations)+
                      ";readbacks="+std::to_string(SharedGpu::GetStats().readbacks-startStats.readbacks));
                DestroyWindow(backdrop);
                check("native_motion_screen_sampling",sampled>0 && black==0,"black_edge_samples="+std::to_string(black)+";samples="+std::to_string(sampled));
            }

            DeleteNote(&secondView);
        }
        check("release_one_pin_keeps_other", SharedGpu::GetStats().pins == 1 && first.hwnd != nullptr);
        SharedGpu::enabled = false;
        auto &view = *g_notes.back();
        const auto count = SharedGpu::GetStats().frames;
        view.angle = .15;
        check("cpu_fallback_presents", RenderNote(view) && view.shadowReady && SharedGpu::GetStats().frames == count);
        SharedGpu::enabled = true;
        view.angle = .19;
        const bool resumed = RenderNote(view);
        if (!_wgetenv(L"PAPERMESS_LEGACY_BACKEND")) check("native_backend_recovery", resumed && (GetWindowLongPtrW(view.hwnd,GWL_EXSTYLE)&WS_EX_NOREDIRECTIONBITMAP) && !(GetWindowLongPtrW(view.hwnd,GWL_EXSTYLE)&WS_EX_LAYERED), "style="+std::to_string(GetWindowLongPtrW(view.hwnd,GWL_EXSTYLE)));
        check("gpu_resume_and_detach", resumed && SharedGpu::GetStats().frames > count &&
                                           DetachNoteView(view) && SharedGpu::GetStats().textures == 0 && SharedGpu::GetStats().pins == 0);
        g_notes.clear();
    }
    ShutdownRenderScheduler();
    SharedGpu::Shutdown();
    return all && out ? 0 : 4;
}

int RunGpuLifecycleStressTest()
{
    using namespace PaperBenchmark;

    const int NOTE_COUNT = _wgetenv(L"PAPERMESS_STRESS_100") ? 100 : 50;
    constexpr int CYCLES = 20;
    constexpr int CLEANUP_WAIT_MS = 2000;

    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);

    if (ec || !g_notes.empty())
        return 2;

    std::ofstream out(
        std::filesystem::path(
            L"outputs/gpu_lifecycle_stress.csv"),
        std::ios::trunc);

    if (!out)
        return 2;

    out << "cycle,phase,notes,"
           "working_mib,private_mib,"
           "process_handles,user_handles,gdi_handles,"
           "gpu_local_mib,gpu_local_budget_mib,"
           "gpu_nonlocal_mib,gpu_nonlocal_budget_mib,"
           "gpu_local_valid,gpu_nonlocal_valid,"
           "gpu_pins,gpu_textures,gpu_readbacks,"
           "gpu_presentations,gpu_failures,"
           "system_memory_load,status\n";

    RECT work{};

    if (!SystemParametersInfoW(
            SPI_GETWORKAREA, 0, &work, 0))
        return 3;

    g_clickThrough = true;

    bool all = true;

    auto sample = [&](int cycle,
                      const char *phase,
                      bool operation)
    {
        const auto process =
            HardwareMonitor::ReadProcess();

        const auto system =
            HardwareMonitor::ReadSystem();

        const auto gpu =
            SharedGpu::QueryMemory();

        const auto stats =
            SharedGpu::GetStats();

        const bool ok =
            operation &&
            process.valid &&
            system.valid &&
            stats.readbacks == 0 &&
            stats.failures == 0;

        out << cycle << ','
            << phase << ','
            << g_notes.size() << ','
            << HardwareMonitor::ToMiB(process.workingSet) << ','
            << HardwareMonitor::ToMiB(process.privateBytes) << ','
            << process.handles << ','
            << process.userObjects << ','
            << process.gdiObjects << ','
            << HardwareMonitor::ToMiB(gpu.localUsage) << ','
            << HardwareMonitor::ToMiB(gpu.localBudget) << ','
            << HardwareMonitor::ToMiB(gpu.nonLocalUsage) << ','
            << HardwareMonitor::ToMiB(gpu.nonLocalBudget) << ','
            << gpu.localValid << ','
            << gpu.nonLocalValid << ','
            << stats.pins << ','
            << stats.textures << ','
            << stats.readbacks << ','
            << stats.presentations << ','
            << stats.failures << ','
            << system.memoryLoad << ','
            << (ok ? "ok" : "failed")
            << '\n';

        out.flush();

        return ok && bool(out);
    };

    all = sample(0, "initial", true);

    for (int cycle = 1;
         cycle <= CYCLES && all;
         ++cycle)
    {
        bool created = true;

        // Keep geometry and workload identical
        // across every cycle.
        for (int i = 0; i < NOTE_COUNT; ++i)
        {
            auto note = std::make_unique<Note>();

            note->text =
                L"GPU lifecycle " +
                std::to_wstring(i);

            note->width = 320;
            note->height = 244;
            note->colorIndex = i % COLOR_COUNT;

            POINT center{
                work.left + 200 + (i % 8) * 60,
                work.top + 200 + (i / 8) * 45};

            if (!CreateNoteWindow(
                    std::move(note), center))
            {
                created = false;
                break;
            }
        }

        const bool createWait = Wait(250);

        all = sample(
            cycle,
            "created",
            created &&
                createWait &&
                g_notes.size() == NOTE_COUNT &&
                SharedGpu::GetStats().pins == NOTE_COUNT);

        // Exercise geometry updates and GPU presentation.
        if (all)
        {
            bool rendered = true;

            for (int frame = 0; frame < 12; ++frame)
            {
                for (int i = 0; i < 5; ++i)
                {
                    auto &note = *g_notes[i];

                    note.angle =
                        0.05 * (frame + 1);

                    rendered =
                        RenderNote(note) && rendered;
                }

                if (!Wait(16))
                {
                    rendered = false;
                    break;
                }
            }

            all = sample(
                cycle,
                "rendered",
                rendered);
        }

        // Always clean up, even after a failed test.
        bool detached = true;

        for (auto &note : g_notes)
        {
            if (note->hwnd || note->shadow)
            {
                detached =
                    DetachNoteView(*note) &&
                    detached;
            }
        }

        g_notes.clear();

        const auto stats = SharedGpu::GetStats();

        const bool released =
            detached &&
            stats.pins == 0 &&
            stats.textures == 0;

        const bool immediate = sample(
            cycle,
            "cleanup_immediate",
            released);

        const bool waited = Wait(CLEANUP_WAIT_MS);

        const bool delayed = sample(
            cycle,
            "cleanup_delayed",
            released && waited);

        all = all && immediate && delayed;
    }

    // Observe deferred release without destroying
    // the shared graphics device.
    const bool finalWait = Wait(10000);

    const bool finalSample = sample(
        CYCLES,
        "final_10s",
        all && finalWait);

    all = all && finalSample;

    ShutdownRenderScheduler();
    SharedGpu::Shutdown();

    return all && out ? 0 : 4;
}

int RunSchedulerLifecycleStressTest()
{
    using namespace PaperBenchmark;

    constexpr int CYCLES = 100;
    constexpr int WARMUP = 5;

    std::error_code ec;
    std::filesystem::create_directories(L"outputs", ec);

    if (ec || !g_notes.empty())
        return 2;

    std::ofstream out(
        std::filesystem::path(
            L"outputs/scheduler_lifecycle_stress.csv"),
        std::ios::trunc);

    if (!out)
        return 2;

    out << "cycle,phase,notes,running,pending,"
           "frames,working_mib,private_mib,"
           "process_handles,user_handles,gdi_handles,"
           "gpu_pins,gpu_textures,gpu_failures,"
           "gpu_readbacks,status\n";

    RECT work{};

    if (!SystemParametersInfoW(
            SPI_GETWORKAREA, 0, &work, 0))
        return 3;

    g_clickThrough = true;

    bool all = true;

    auto sample = [&](int cycle,
                      const char *phase,
                      bool operation)
    {
        const auto process =
            HardwareMonitor::ReadProcess();

        const auto gpu =
            SharedGpu::GetStats();

        const bool ok =
            operation &&
            process.valid &&
            gpu.failures == 0 &&
            gpu.readbacks == 0;

        out << cycle << ','
            << phase << ','
            << g_notes.size() << ','
            << RenderSchedulerRunning() << ','
            << RenderSchedulerPending() << ','
            << RenderSchedulerFrames() << ','
            << HardwareMonitor::ToMiB(
                   process.workingSet)
            << ','
            << HardwareMonitor::ToMiB(
                   process.privateBytes)
            << ','
            << process.handles << ','
            << process.userObjects << ','
            << process.gdiObjects << ','
            << gpu.pins << ','
            << gpu.textures << ','
            << gpu.failures << ','
            << gpu.readbacks << ','
            << (ok ? "ok" : "failed")
            << '\n';

        out.flush();

        return ok && bool(out);
    };

    all = sample(0, "initial", true);

    int completed = 0;

    for (int cycle = 1;
         cycle <= CYCLES && all;
         ++cycle)
    {
        auto note = std::make_unique<Note>();

        note->text =
            L"Scheduler lifecycle " +
            std::to_wstring(cycle);

        note->width = 320;
        note->height = 244;

        POINT center{
            (work.left + work.right) / 2,
            (work.top + work.bottom) / 2};

        if (!CreateNoteWindow(
                std::move(note), center))
        {
            all = sample(
                cycle, "create_failed", false);
            break;
        }

        auto &n = *g_notes.back();

        const auto framesBefore =
            RenderSchedulerFrames();

        bool rendered = true;

        // Repeatedly start the real scheduler.
        for (int frame = 0; frame < 8; ++frame)
        {
            n.angle = 0.05 * (frame + 1);

            const auto before =
                RenderSchedulerFrames();

            QueueAnimationRender(n);

            const bool armed =
                RenderSchedulerRunning();

            const bool waited = Wait(50);

            const bool delivered =
                RenderSchedulerFrames() > before;

            rendered =
                rendered &&
                armed &&
                waited &&
                delivered;

            if (!rendered)
                break;
        }

        all = sample(
            cycle,
            "rendered",
            rendered &&
                RenderSchedulerFrames() >=
                    framesBefore + 8);

        StopBendingTimer(n);
        ForgetPendingRender(n);

        const bool idleWait = Wait(100);

        const bool idle =
            idleWait &&
            !RenderSchedulerRunning() &&
            RenderSchedulerPending() == 0;

        const bool idleSample =
            sample(cycle, "idle", idle);

        // Also exercise deletion while a frame
        // is queued but has not been delivered.
        QueueAnimationRender(n);

        const bool queued =
            RenderSchedulerRunning() &&
            RenderSchedulerPending() > 0;

        const bool detached =
            DetachNoteView(n);

        if (detached)
            g_notes.clear();

        const bool cleanupWait = Wait(100);

        const auto gpu =
            SharedGpu::GetStats();

        const bool cleaned =
            queued &&
            detached &&
            cleanupWait &&
            g_notes.empty() &&
            !RenderSchedulerRunning() &&
            RenderSchedulerPending() == 0 &&
            gpu.pins == 0 &&
            gpu.textures == 0;

        const bool cleanupSample =
            sample(cycle, "cleanup", cleaned);

        all = all &&
              idleSample &&
              cleanupSample;

        if (all)
            completed = cycle;

        if (cycle == WARMUP && all)
        {
            all = sample(
                cycle, "warmup_complete", true);
        }
    }

    const bool finalWait = Wait(10000);

    all = sample(
              completed,
              "final_10s",
              all &&
                  completed == CYCLES &&
                  finalWait &&
                  g_notes.empty() &&
                  !RenderSchedulerRunning() &&
                  RenderSchedulerPending() == 0) &&
          all;

    ShutdownRenderScheduler();

    all = sample(
              completed,
              "scheduler_shutdown",
              !RenderSchedulerRunning() &&
                  RenderSchedulerPending() == 0) &&
          all;

    SharedGpu::Shutdown();

    return all && out ? 0 : 4;
}
