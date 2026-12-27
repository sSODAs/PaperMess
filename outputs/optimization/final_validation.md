# Final validation — Optimize-v2

**Automated diagnostic verdict — PASS. Performance and visual release verdict — FAIL / MANUAL VALIDATION REQUIRED.**

Release code through 6c3f237 ran the original GPU, interaction polish, image transform, window attachment, startup restore, view lifecycle, render cache, render scheduler, lazy resource, isolated crash verification, GPU lifecycle, scheduler lifecycle and scheduler benchmark commands. All 13 exited with code 0 in validation. Native backend recovery is a subtest of the GPU diagnostic. The crash writer was intentionally terminated after its ready marker, then the verifier checked both snapshots. No startup registration or installer run was requested.

## Performance gates

The preferred alternating comparison used three pairs. Average per-process Intel 3D utilization declined 23.75% against a 30% goal. Drag render P95 increased 3.56% to 1.582 ms. Resize P95 declined 16.13% to 5.497 ms. Both are CPU submission measurements. The broader 36-step resize trace exceeded 16.67 ms P95 in 8 of 15 size/run combinations, reaching 23.17 ms. Smaller P95 in the narrow trace does not establish smooth resize across sizes. Interaction P99 in the final runs was 2.18 ms for drag and 9.49 ms for resize. Historical P99 and input-to-display latency are N/A.

Matched scheduler medians at 100 notes follow. CPU is a share of total machine capacity. Memory is MiB at phase end. Local is DXGI local usage and can include shared system memory on Intel.

| Scenario | CPU % old → new | Working set old → new | Private old → new | Local old → new | Render calls old → new |
|---|---:|---:|---:|---:|---:|
| Idle | 0.000 → 0.024 | 230.55 → 83.73 | 223.80 → 76.61 | 395.06 → 245.71 | 0 → 0 |
| One moving | 0.760 → 0.643 | 229.58 → 83.64 | 222.81 → 76.57 | 395.06 → 250.02 | 297 → 212 |
| Five moving | 3.925 → 1.776 | 229.77 → 83.66 | 223.01 → 76.57 | 411.59 → 262.96 | 1395 → 1054 |
| Settle one | 0.390 → 0.455 | 229.58 → 83.64 | 222.81 → 76.57 | 395.06 → 250.02 | 126 → 103 |

Matched late scheduler tick fractions were 1.812%, 0.978%, 0.105% originally and 0.236%, 0.158%, 0.053% after changes. The median fell below 1%. Scheduler timing includes periods with active physics and is separate from scan-out timing. No direct causal attribution to one patch is possible.

## Correctness and lifecycle

* All 204 matched scheduler rows and 282 extended rows reported ok. No primary-path GPU readbacks or GPU failures appeared. All 15 extended idle samples had zero note render calls. Simultaneous motion applies at counts above one.
* Input peak was one sample in every burst. Release, capture loss, detach, geometry invalidation, rigid translation, resize capacity, final shrink, scheduler drain and idle checks passed. There is no physical 1000 Hz device measurement.
* GPU stress completed 20 cycles of 100 notes with 3,200 presentations. After 10 seconds, zero tracked pins and textures remained. Working set was 60.19 MiB, private memory 52.55 MiB and DXGI local usage 241.08 MiB versus 207.46, 199.96 and 387.50 originally. Persistent graphics allocations and process handles remain above cold start. Zero leaks is unproven. Scheduler stress completed 100 cycles, 800 frames and zero pending work on shutdown.
* GPU motion reported 120 successful presentations and zero black samples across 4,080 edge probes. Scalar row comparison and CPU image parity tests passed. Curved mean channel error was 0.069301 with maximum 63 and fraction over 12 of 0.000003. Curved shadow maximum error was one channel level. These probes do not exclude transient flashes or interaction defects.

## MANUAL VALIDATION REQUIRED

On an 8 GiB integrated-only PC and on hybrid displays at 60, 75, 120 and 144 Hz, check capture changes and rapid reversals at 125/500/1000 Hz, peel and settling, release during resize, text layout, attachments and sidebar drop. Inspect the paper edge, shadow alignment, click-through to other applications, acrylic and adaptive contrast during expansion and collapse. Check black or white flashes, stale scaling, flicker and jumps. Repeat under display changes and actual device loss. Record input-to-display time, power and DWM cost with an external trace. Review retained memory with a driver-aware leak tool. No manual item is marked passed.

The workspace contains the Release launcher and PaperMessCore.dll together under build/Release. No installer, merge or push was performed.
