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

Captured motion uses a per-view mailbox. The UI-thread frame clock consumes the latest pointer, samples live resize, advances active solvers and drains the render queue under a soft budget. Release processes final coordinates before ending capture. DirectComposition uses one shared D3D11 device, cached per-window layers and a CPU fallback. A single expensive submission can still exceed the budget.

Run diagnostics in a fresh working directory to preserve prior CSVs. Use `--benchmark-interaction` for scripted motion and resize, `--benchmark` for scheduler workloads, or set `PAPERMESS_MATRIX=1` with `--benchmark` for extra synthetic scenarios. Set `PAPERMESS_STRESS_100=1` for the 100-note variant of `--gpu-lifecycle-stress`. The default device follows the system selection. Use `PAPERMESS_GPU=minimum` or `high` for DXGI preference comparisons. Check the selected device in the local GPU log.

For a 12-second five-note movement trace, set `PAPERMESS_FIVE=1` and run `--benchmark-interaction`. The FPS field counts aggregate note renders. Divide by five for the average rate per note. A scheduler batch commits after RenderNote returns, so its commit cost is outside the individual CPU render samples.

Set `PAPERMESS_PROFILE_GPU=1` with `--gpu-render-test` to write `outputs/gpu_passes.csv` and compare retained dirty regions with full redraws. D3D11 timestamps bracket complete draw passes including setup and clears. The diagnostic runs offscreen without DirectComposition and waits for the queries only in the test process. Both flags are enabled by presence, so remove them from the environment to disable them.

Generated `outputs/` are local benchmark data. Keep original results for comparison; do not put workspace files into git.
