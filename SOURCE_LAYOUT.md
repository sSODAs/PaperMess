# PaperMess source map

- `src/main.cpp`: startup, global hotkeys, controller and shutdown.
- `src/app/AppContext.h`: shared note data/view model and module contracts.
- `src/model/PaperFormat.h`: font families and size presets.
- `src/render/`: CPU rasterization, rotation, materials, shadow and texture cache; NoteRenderer integrates them.
- `src/physics/`: XPBD bending and peel/stick state.
- `src/interaction/`: input gestures, editing commands, scheduler and coalescing queue.
- `src/window/`: Win32 note lifecycle, Z-order, Desktop and external-window attachment.
- `src/text/`: DirectWrite rich-text layout, selection and drawing.
- `src/ui/`: custom settings panel and workspace drawer.
- `src/workspace/`: durable serialization, auto-save and restore.
- `src/diagnostics/`: isolated test modes and benchmark CSV generation.

Build with `cmake -S . -B build`, then `cmake --build build --config Release`.
In VS Code, use CMake Tools as the C/C++ configuration provider and select the installed MSVC x64 kit. The C++ extension must parse the CMake target with its actual compiler and include paths. The new source files have explicit prerequisites; no diagnostics are disabled.

The scheduler coalesces animation requests into a single UI-thread queue. It advances every active solver, presents pending frames fairly within a soft budget, and stops the single timer when no work remains. Text editing, rotation and resize remain synchronous. It is not a GPU renderer and cannot preempt an expensive rasterization call.

Generated `outputs/` are local benchmark data. Keep original results for comparison; do not put workspace files into git.