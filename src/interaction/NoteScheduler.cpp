#include "app/AppContext.h"
#include "render/NoteRenderer.h"
#include "diagnostics/PaperBenchmark.h"
#include "interaction/SchedulerQueue.h"

// A single UI-thread timer, armed only for active physics or dirty frames.
// Keep the legacy solver and a soft render budget. One expensive frame may
// exceed the budget, but it cannot cause an unbounded batch of stale frames.
namespace
{
    constexpr UINT FRAME_MS = 16;
    constexpr double SOFT_BUDGET_MS = 12.;
    UINT_PTR timer = 0;
    PaperScheduler::Queue<Note> pending;
    bool ticking = false;
    uint64_t coalesced = 0, frames = 0;
    void CALLBACK OnTick(HWND, UINT, UINT_PTR id, DWORD);
    bool HasPhysics()
    {
        for (const auto &n : g_notes)
            if (n->bendingClock)
                return true;
        return false;
    }
    void SleepIfIdle()
    {
        if (timer && !ticking && pending.Empty() && !HasPhysics())
        {
            KillTimer(nullptr, timer);
            timer = 0;
        }
    }
    bool Arm()
    {
        if (timer)
            return true;
        timer = SetTimer(nullptr, 0, FRAME_MS, OnTick);
        return timer != 0;
    }
    void Recover(Note &n)
    {
        n.bendingClock = 0;
        pending.Forget(&n);
        PaperPeel::Cancel(n.peel, n.bending);
        if (n.hwnd && IsWindow(n.hwnd))
            RenderNote(n);
    }
    void CALLBACK OnTick(HWND, UINT, UINT_PTR id, DWORD)
    {
        if (!timer || id != timer || ticking)
            return;
        ticking = true;
        const ULONGLONG now = GetTickCount64();
        // Physics first. All active notes receive elapsed time independently of the
        // number of raster frames we can afford to present this tick.
        for (auto &ptr : g_notes)
        {
            auto &n = *ptr;
            if (!n.bendingClock)
                continue;
            if (!n.hwnd || !IsWindowVisible(n.hwnd))
            {
                PaperPeel::Cancel(n.peel, n.bending);
                n.bendingClock = 0;
                pending.Forget(&n);
                continue;
            }
            if (!PaperPeel::NeedsTick(n.peel, n.bending))
            {
                n.bendingClock = 0;
                if (n.previewFrame && !pending.Push(&n)) ++coalesced;
                continue;
            }
            const auto previous = n.bending;
            const double dt = double(now - n.bendingClock) * .001;
            n.bendingClock = now ? now : 1;
            {
                PaperBenchmark::Scope perf(PaperBenchmark::Kind::Physics);
                PaperPeel::Advance(n.peel, n.bending, dt);
            }
            if (previous.angle != n.bending.angle || previous.lift != n.bending.lift || previous.pinRows != n.bending.pinRows)
            {
                if (!pending.Push(&n))
                    ++coalesced;
            }
            if (!PaperPeel::NeedsTick(n.peel, n.bending)) {
                n.bendingClock = 0;
                if (n.previewFrame && !pending.Push(&n)) ++coalesced;
            }
        }
        const auto start = PaperBenchmark::Clock::now();
        while (!pending.Empty())
        {
            Note *n = pending.Pop();
            if (n && IsLiveNote(n) && n->hwnd && IsWindowVisible(n->hwnd))
            {
                if (RenderNote(*n))
                    ++frames;
                else
                {
                    Recover(*n);
                    OutputDebugStringW(L"PaperMess: scheduled frame failed; restored rest state.\n");
                }
                if (PaperBenchmark::Millis(PaperBenchmark::Clock::now() - start) >= SOFT_BUDGET_MS)
                    break;
            }
        }
        ticking = false;
        SleepIfIdle();
    }
}
void StopBendingTimer(Note &n)
{
    n.bendingClock = 0;
    pending.Forget(&n);
    SleepIfIdle();
}
void StartBendingTimer(Note &n)
{
    if (!n.hwnd || !PaperPeel::NeedsTick(n.peel, n.bending))
        return;
    if (!n.bendingClock)
    {
        n.bendingClock = GetTickCount64();
        if (!n.bendingClock)
            n.bendingClock = 1;
    }
    if (!Arm())
    {
        Recover(n);
        SleepIfIdle();
    }
}
void QueueAnimationRender(Note &n)
{
    if (!n.hwnd || !IsWindowVisible(n.hwnd))
        return;
    if (!pending.Push(&n))
        ++coalesced;
    if (!Arm())
    {
        pending.Forget(&n);
        if (!RenderNote(n))
            Recover(n);
    }
}
void ForgetPendingRender(Note &n)
{
    pending.Forget(&n);
    SleepIfIdle();
}
void ShutdownRenderScheduler()
{
    if (timer)
        KillTimer(nullptr, timer);
    timer = 0;
    pending.Clear();
    for (auto &n : g_notes)
        n->bendingClock = 0;
}
bool RenderSchedulerRunning() { return timer != 0; }
size_t RenderSchedulerPending() { return pending.Size(); }
uint64_t RenderSchedulerFrames() { return frames; }
uint64_t RenderSchedulerCoalesced() { return coalesced; }