#pragma once
#include "app/AppContext.h"

// One lazily-created hardware D3D11 renderer, used only on the UI thread.
// Each HWND keeps its own Win32 layered presentation and hit testing.
namespace SharedGpu
{
    struct Stats
    {
        uint64_t devices = 0, frames = 0, uploads = 0, hits = 0, failures = 0;
        size_t textures = 0;
    };
    inline bool enabled = true;
    Stats GetStats();
    bool Available();
    bool Present(Note &note, HDC screen, const uint32_t *pixels, int canvas,
                 POINT *destination, bool cacheable, bool textureHit, bool reuseShadow);
    void Forget(const Note *note);
    void Shutdown();
    // Diagnostic readback uses precisely the production shader pipeline.
    bool Capture(Note &note, const uint32_t *pixels, int canvas, bool textureHit,
                 std::vector<uint32_t> &paper, std::vector<uint32_t> &shadow);
}
