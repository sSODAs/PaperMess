
#pragma once

#include <windows.h>
#include <psapi.h>
#include <cstdint>

namespace HardwareMonitor
{
    constexpr double MiB = 1024.0 * 1024.0;

    struct SystemInfo
    {
        DWORD logicalCores = 1;

        uint64_t totalRam = 0;
        uint64_t availableRam = 0;

        DWORD memoryLoad = 0;

        bool valid = false;
    };

    struct ProcessInfo
    {
        uint64_t workingSet = 0;
        uint64_t privateBytes = 0;

        DWORD handles = 0;
        DWORD gdiObjects = 0;
        DWORD userObjects = 0;

        bool valid = false;
    };

    inline SystemInfo ReadSystem()
    {
        SystemInfo info{};

        info.logicalCores =
            GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);

        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);

        if (GlobalMemoryStatusEx(&memory))
        {
            info.totalRam = memory.ullTotalPhys;
            info.availableRam = memory.ullAvailPhys;
            info.memoryLoad = memory.dwMemoryLoad;
            info.valid = true;
        }

        return info;
    }

    inline ProcessInfo ReadProcess()
    {
        ProcessInfo info{};

        HANDLE process = GetCurrentProcess();

        PROCESS_MEMORY_COUNTERS_EX memory{};
        memory.cb = sizeof(memory);

        info.valid = K32GetProcessMemoryInfo(
                         process,
                         reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory),
                         sizeof(memory)) != FALSE;

        if (info.valid)
        {
            info.workingSet = memory.WorkingSetSize;
            info.privateBytes = memory.PrivateUsage;
        }

        GetProcessHandleCount(process, &info.handles);

        info.gdiObjects =
            GetGuiResources(process, GR_GDIOBJECTS);

        info.userObjects =
            GetGuiResources(process, GR_USEROBJECTS);

        return info;
    }

    inline bool HasMemoryPressure(const SystemInfo &info)
    {
        if (!info.valid)
            return false;

        constexpr uint64_t minAvailable =
            512ull * 1024ull * 1024ull;

        return info.memoryLoad >= 90 ||
               info.availableRam < minAvailable;
    }

    inline double ToMiB(uint64_t bytes)
    {
        return static_cast<double>(bytes) / MiB;
    }
}
