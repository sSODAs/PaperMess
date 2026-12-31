#pragma once
#include "app/AppContext.h"

// One lazily-created hardware D3D11 renderer, used only on the UI thread.
// Each active note owns composition surfaces; GPU-to-CPU readback is diagnostic only.
namespace SharedGpu
{

    struct MemoryInfo
    {
        uint64_t localUsage = 0;
        uint64_t localBudget = 0;

        uint64_t nonLocalUsage = 0;
        uint64_t nonLocalBudget = 0;

        bool localValid = false;
        bool nonLocalValid = false;

        double LocalPressure() const
        {
            return localValid && localBudget
                       ? double(localUsage) / double(localBudget)
                       : 0.0;
        }

        double NonLocalPressure() const
        {
            return nonLocalValid && nonLocalBudget
                       ? double(nonLocalUsage) / double(nonLocalBudget)
                       : 0.0;
        }
    };

    MemoryInfo QueryMemory();

    struct Stats
    {
        uint64_t devices = 0, frames = 0, uploads = 0, hits = 0, failures = 0;
        uint64_t readbacks = 0, presentations = 0, surfaces = 0;
        uint64_t draws = 0, meshes = 0, shadows = 0, commits = 0, waitMicros = 0, copiedPixels = 0;
        size_t textures = 0, pins = 0;
    };
    inline bool enabled = true;
    Stats GetStats();
    bool Available();
    bool PrepareCpuShadow(Note &note);
    bool Present(Note &note, HDC screen, const uint32_t *pixels, int canvas,
                 POINT *destination, bool cacheable, bool textureHit, bool reuseShadow);
    void Forget(const Note *note);
    void BeginBatch();
    void EndBatch();
    void Shutdown();
    // Diagnostic readback uses precisely the production shader pipeline.
    bool VerifyDirtyRegions(Note &note, const uint32_t *pixels, int canvas);
    bool ProfilePasses(Note &note, const uint32_t *pixels, int canvas);
    bool Capture(Note &note, const uint32_t *pixels, int canvas, bool textureHit,
                 std::vector<uint32_t> &paper, std::vector<uint32_t> &shadow);
}
