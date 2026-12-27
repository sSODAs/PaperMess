#pragma once
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <vector>
#include "diagnostics/HardwareMonitor.h"
#include "render/SharedGpuRenderer.h"

namespace PaperBenchmark
{
    using Clock = std::chrono::steady_clock;
    inline double Millis(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
    enum class Kind
    {
        Render,
        Physics,
        Snapshot
    };
    struct Stats
    {
        uint64_t count = 0;
        double sum = 0, maximum = 0;
        std::vector<double> samples;
        void Reset()
        {
            count = 0;
            sum = maximum = 0;
            samples.clear();
            samples.reserve(4096);
        }
        void Add(double ms)
        {
            ++count;
            sum += ms;
            maximum = std::max(maximum, ms);
            if (samples.size() < 4096)
                samples.push_back(ms);
        }
        double Mean() const { return count ? sum / double(count) : 0.; }
        double Percentile(size_t pct) const
        {
            if (samples.empty())
                return 0.;
            auto s = samples;
            size_t i = (s.size() * pct + 99) / 100 - 1;
            std::nth_element(s.begin(), s.begin() + i, s.end());
            return s[i];
        }
        double P95() const { return Percentile(95); }
    };
    inline bool enabled = false;
    inline uint64_t textureHits = 0, textureMisses = 0, shadowHits = 0, shadowMisses = 0;
    inline std::array<Stats, 3> stats;
    struct Scope
    {
        Kind kind;
        bool on;
        Clock::time_point start;
        explicit Scope(Kind k) : kind(k), on(enabled), start(on ? Clock::now() : Clock::time_point{}) {}
        ~Scope()
        {
            if (on)
                stats[static_cast<size_t>(kind)].Add(Millis(Clock::now() - start));
        }
    };
    inline uint64_t Ticks(FILETIME t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; }
    struct Resources
    {
        double cpuMs = 0, workingMiB = 0, privateMiB = 0;
        DWORD user = 0, gdi = 0, handles = 0;
        bool valid = false;
    };
    inline Resources Sample()
    {
        Resources r;
        HANDLE p = GetCurrentProcess();
        FILETIME a{}, b{}, k{}, u{};
        PROCESS_MEMORY_COUNTERS_EX m{};
        m.cb = sizeof(m);
        const BOOL times = GetProcessTimes(p, &a, &b, &k, &u);
        const BOOL mem = K32GetProcessMemoryInfo(p, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&m), sizeof(m));
        const BOOL handles = GetProcessHandleCount(p, &r.handles);
        r.cpuMs = (Ticks(k) + Ticks(u)) / 10000.;
        r.workingMiB = m.WorkingSetSize / 1048576.;
        r.privateMiB = m.PrivateUsage / 1048576.;
        r.user = GetGuiResources(p, GR_USEROBJECTS);
        r.gdi = GetGuiResources(p, GR_GDIOBJECTS);
        r.valid = times && mem && handles;
        return r;
    }
    inline bool Pump()
    {
        MSG msg{};
        for (int i = 0; i < 128 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++i)
        {
            if (msg.message == WM_QUIT)
                return false;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return !(GetAsyncKeyState(VK_ESCAPE) & 0x8000);
    }
    inline bool Wait(double ms)
    {
        const auto begin = Clock::now();
        while (Millis(Clock::now() - begin) < ms)
        {
            if (!Pump())
                return false;
            MsgWaitForMultipleObjectsEx(0, nullptr, 5, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
        return Pump();
    }

    inline bool Open(std::ofstream &out, const wchar_t *path = L"outputs/performance_baseline.csv")
    {
        std::error_code ec;
        std::filesystem::create_directories(L"outputs", ec);
        if (ec)
            return false;
        out.open(std::filesystem::path(path), std::ios::trunc);
        if (!out)
            return false;
        out << "notes,phase,requested_active,wall_ms,cpu_machine_pct,cpu_one_core_pct,working_set_mib,private_mib,user_handles,gdi_handles,process_handles,render_calls,render_mean_ms,render_p95_ms,render_max_ms,render_p95_samples,physics_calls,physics_mean_ms,physics_p95_ms,physics_max_ms,snapshot_calls,snapshot_mean_ms,snapshot_p95_ms,metrics_valid,status,texture_hits,texture_misses,shadow_hits,shadow_misses,"
               "system_ram_mib,available_ram_mib,"
               "system_memory_load,"
               "gpu_local_usage_mib,gpu_local_budget_mib,"
               "gpu_nonlocal_usage_mib,gpu_nonlocal_budget_mib,"
               "gpu_local_valid,gpu_nonlocal_valid,"
               "gpu_readbacks,gpu_presentations,"
               "gpu_failures,gpu_pins\n";
        out << std::fixed << std::setprecision(4);
        return true;
    }

    inline void Begin()
    {
        for (auto &s : stats)
            s.Reset();
        textureHits = textureMisses = shadowHits = shadowMisses = 0;
        enabled = true;
    }
    inline void Row(std::ofstream &out, int notes, const char *phase, int active, Clock::time_point start, const Resources &before, bool ok)
    {
        enabled = false;
        const double wall = Millis(Clock::now() - start);
        const auto after = Sample();
        const double core = wall > 0 ? 100. * (after.cpuMs - before.cpuMs) / wall : 0.;
        const DWORD cores = std::max<DWORD>(1, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
        out << notes << ',' << phase << ',' << active << ',' << wall << ',' << core / cores << ',' << core << ',' << after.workingMiB << ',' << after.privateMiB << ',' << after.user << ',' << after.gdi << ',' << after.handles;
        for (size_t i = 0; i < stats.size(); ++i)
        {
            const auto &s = stats[i];
            out << ',' << s.count << ',' << s.Mean() << ',' << s.P95();
            if (i < 2)
                out << ',' << s.maximum;
            if (i == 0)
                out << ',' << s.samples.size();
        }
        out << ','
            << (before.valid && after.valid ? 1 : 0)
            << ','
            << (ok ? "ok" : "aborted_or_failed")
            << ',' << textureHits
            << ','
            << textureMisses
            << ','
            << shadowHits
            << ','
            << shadowMisses;

        const auto system = HardwareMonitor::ReadSystem();
        const auto gpu = SharedGpu::QueryMemory();
        const auto gpuStats = SharedGpu::GetStats();

        out << ','
            << HardwareMonitor::ToMiB(system.totalRam)
            << ','
            << HardwareMonitor::ToMiB(system.availableRam)
            << ','
            << system.memoryLoad
            << ','
            << HardwareMonitor::ToMiB(gpu.localUsage)
            << ','
            << HardwareMonitor::ToMiB(gpu.localBudget)
            << ','
            << HardwareMonitor::ToMiB(gpu.nonLocalUsage)
            << ','
            << HardwareMonitor::ToMiB(gpu.nonLocalBudget)
            << ','
            << gpu.localValid
            << ','
            << gpu.nonLocalValid
            << ','
            << gpuStats.readbacks
            << ','
            << gpuStats.presentations
            << ','
            << gpuStats.failures
            << ','
            << gpuStats.pins
            << '\n';

        out.flush();
    }
} // namespace PaperBenchmark
