#include "app/AppContext.h"
#include "render/NoteRenderer.h"
#include "diagnostics/PaperBenchmark.h"
#include "interaction/SchedulerQueue.h"
#include "render/AdaptiveRender.h"
#include "render/SharedGpuRenderer.h"
#include "diagnostics/HardwareMonitor.h"
#include "interaction/FrameTimer.h"
#include <fstream>
#include <filesystem>

// A single UI-thread timer, armed only for active physics or dirty frames.
// Keep the legacy solver and a soft render budget. One expensive frame may
// exceed the budget, but it cannot cause an unbounded batch of stale frames.
namespace
{
    UINT activeFrameMs = 0;
    ULONGLONG lastHardwareSample = 0;
    PaperBenchmark::Clock::time_point lastTick{};
    double tickIntervalSum = 0.0;
    double tickIntervalMax = 0.0;
    uint64_t tickIntervalCount = 0;
    uint64_t lateTicks = 0;
    PaperTiming::FrameTimer frameTimer;
    PaperScheduler::Queue<Note> pending;
    bool ticking = false;
    uint64_t coalesced = 0, frames = 0;
    void OnTick();

    // Compare against the last presented pose so small changes accumulate.
    // Segment displacements are bounded by length * absolute angle change.
    bool VisibleMotion(const Note &note)
    {
        if (!note.shadowReady || !note.shadowStamp || note.previewFrame)
            return true;
        const auto &last = *note.shadowStamp;
        const auto &pose = note.bending;
        if (last.width != note.width || last.height != note.height ||
            last.rotation != note.angle || last.curved != PaperBending::Curved(pose))
            return true;
        if (!last.curved)
            return false;
        if (last.pins != pose.pinRows)
            return true;
        double bound = std::abs(last.lift - pose.lift);
        const double step = (note.height - 2.0 * MARGIN) / PaperBending::ROWS;
        for (int i = 0; i < PaperBending::ROWS; ++i)
            bound += 1.25 * step * std::abs(last.angles[i] - pose.angle[i]);
        return bound >= 0.1;
    }

    bool HasPhysics()
    {
        for (const auto &n : g_notes)
            if (n->bendingClock)
                return true;
        return false;
    }

    bool HasPointerWork()
    {
        for (const auto &n : g_notes)
            if (n->pendingMove || (n->resizing && n->resizeTimerActive))
                return true;
        return false;
    }

    void SleepIfIdle()
    {
        if (frameTimer.Running() &&
            !ticking &&
            pending.Empty() &&
            !HasPhysics() &&
            !HasPointerWork() &&
            !SidebarSliding())
        {
            frameTimer.Stop();
            lastTick = {};
            activeFrameMs = 0;
        }
    }

    bool Arm()
    {
        if (frameTimer.Running())
            return true;

        activeFrameMs =
            AdaptiveRender::controller.Current().frameMs;

        lastTick = {};
        if (frameTimer.Start(activeFrameMs, OnTick))
            return true;
        activeFrameMs = 0;
        return false;
    }

    void Recover(Note &n)
    {
        n.bendingClock = 0;
        pending.Forget(&n);
        PaperPeel::Cancel(n.peel, n.bending);
        if (n.hwnd && IsWindow(n.hwnd))
            RenderNote(n);
    }

    void SampleHardware(ULONGLONG now)
    {
        if (lastHardwareSample &&
            now - lastHardwareSample < 1000)
            return;

        lastHardwareSample = now;

        const auto system = HardwareMonitor::ReadSystem();
        const auto gpu = SharedGpu::QueryMemory();

        const bool pressure =
            HardwareMonitor::HasMemoryPressure(system) ||
            gpu.LocalPressure() >= 0.90 ||
            gpu.NonLocalPressure() >= 0.90;

        AdaptiveRender::controller.SetMemoryPressure(
            pressure);
    }

    void OnTick()
    {
        if (!frameTimer.Running() || ticking)
            return;

        ticking = true;

        const auto tickStart =
            PaperBenchmark::Clock::now();

        if (lastTick.time_since_epoch().count() != 0)
        {
            const double interval = PaperBenchmark::Millis(tickStart - lastTick);
            tickIntervalSum += interval;
            tickIntervalMax = (std::max)(tickIntervalMax, interval);
            ++tickIntervalCount;
            if (interval > activeFrameMs * 1.5)
                ++lateTicks;
        }
        lastTick = tickStart;

        bool renderedAny = false;

        const ULONGLONG now = GetTickCount64();

        SampleHardware(now);

        // Live resize shares this high-resolution clock. A Win32 SetTimer(16)
        // rounds up to the ~15.6 ms system tick and often fires every ~31 ms.
        for (auto &ptr : g_notes)
        {
            if (ptr->pendingMove)
                ConsumePointer(*ptr);
            else if (ptr->resizing && ptr->resizeTimerActive)
                ApplyResize(*ptr);
        }
        if (SidebarSliding())
            SidebarSlideStep();

        const ULONGLONG physicsNow = NowMicros();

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
                RequestDesktopLayout();
                if (!pending.Push(&n))
                    ++coalesced;
                continue;
            }
            const auto previous = n.bending;
            const double dt = double(physicsNow - n.bendingClock) * 1e-6;
            n.bendingClock = physicsNow;
            {
                PaperBenchmark::Scope perf(PaperBenchmark::Kind::Physics);
                PaperPeel::Advance(n.peel, n.bending, dt);
            }
            if ((previous.angle != n.bending.angle || previous.lift != n.bending.lift || previous.pinRows != n.bending.pinRows) && VisibleMotion(n))
            {
                if (!pending.Push(&n))
                    ++coalesced;
            }
            if (!PaperPeel::NeedsTick(n.peel, n.bending))
            {
                n.bendingClock = 0;
                RequestDesktopLayout();
                if (!pending.Push(&n))
                    ++coalesced;
            }
        }

        const auto start = PaperBenchmark::Clock::now();

        SharedGpu::BeginBatch();
        while (!pending.Empty())
        {
            Note *n = pending.Pop();
            if (n && IsLiveNote(n) && n->hwnd && IsWindowVisible(n->hwnd))
            {
                const bool rendered = RenderNote(*n);

                if (rendered)
                {
                    renderedAny = true;
                    ++frames;
                }
                else
                {
                    Recover(*n);
                    OutputDebugStringW(L"PaperMess: scheduled frame failed; restored rest state.\n");
                }
                if (PaperBenchmark::Millis(
                        PaperBenchmark::Clock::now() - start) >= AdaptiveRender::controller.Current().budgetMs)
                {
                    break;
                }
            }
        }

        SharedGpu::EndBatch();
        const double tickMs = PaperBenchmark::Millis(
            PaperBenchmark::Clock::now() - tickStart);

        const bool backlog = !pending.Empty();

        if (renderedAny || backlog)
        {
            AdaptiveRender::controller.Observe(
                tickMs,
                backlog);
        }

        ticking = false;
        SleepIfIdle();

        const UINT desiredFrameMs =
            AdaptiveRender::controller.Current().frameMs;

        if (frameTimer.Running() &&
            desiredFrameMs != activeFrameMs)
        {
            activeFrameMs = desiredFrameMs;
            frameTimer.SetInterval(desiredFrameMs);
            lastTick = {};
        }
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
        n.bendingClock = NowMicros(); // Never zero: it counts from boot.
    }
    if (!Arm())
    {
        Recover(n);
        SleepIfIdle();
    }
}

bool StartFramePacing() { return Arm(); }

void StartResizePacing(Note &n)
{
    // On failure the flag stays false and mouse moves resize directly.
    n.resizeTimerActive = Arm();
}

void StopResizePacing(Note &n)
{
    n.resizeTimerActive = false;
    SleepIfIdle();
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
    frameTimer.Shutdown();

    activeFrameMs = 0;

    pending.Clear();

    for (auto &n : g_notes)
    {
        n->bendingClock = 0;
        n->pendingMove.reset();
        n->resizeTimerActive = false;
    }

    if (tickIntervalCount > 0)
    {
        std::error_code ec;
        std::filesystem::create_directories(L"outputs", ec);
        std::ofstream out(std::filesystem::path(L"outputs/frame_pacing.csv"),
                          std::ios::trunc);
        if (out)
        {
            out << "samples,mean_interval_ms,max_interval_ms,late_ticks\n";
            out << tickIntervalCount << ','
                << tickIntervalSum / tickIntervalCount << ','
                << tickIntervalMax << ',' << lateTicks << '\n';
        }
    }
    lastTick = {};
    tickIntervalSum = 0.0;
    tickIntervalMax = 0.0;
    tickIntervalCount = 0;
    lateTicks = 0;
    lastHardwareSample = 0;
}

bool RenderSchedulerRunning()
{
    return frameTimer.Running();
}

size_t RenderSchedulerPending() { return pending.Size(); }
uint64_t RenderSchedulerFrames() { return frames; }
uint64_t RenderSchedulerCoalesced() { return coalesced; }