# TimeSplitters-X project rules

**TimeSplitters-X only.** The native Xbox rewrite requirement, priority order, decision rule and verification requirements in this file apply exclusively to TimeSplitters-X. Do not apply them to any other project.

## Mandatory native Xbox engine rewrite

Target only the original 64 MiB Xbox. Deliver sustained 60 FPS across all gameplay modes, including busy four-player split screen. The hard floor is 30 FPS. Preserve visual content, sound, controls, gameplay, progression and game speed.

Replace the PS2 architecture. Do not spend rewrite cycles tuning, caching, batching, renaming or otherwise accelerating the existing PS2 execution paths. Do not retain them as production fallbacks. Use the existing implementation and measurements as references for behavior and cost. Original assets may be inputs to offline conversion.

The following seven replacements are required.

1. **Geometry.** Convert models and levels offline into Xbox-native vertex and index buffers. Supply a Windows installer that performs the conversion ahead of play.
2. **Rendering.** Submit Xbox scene data directly to NV2A. Eliminate runtime PS2 display-list construction, DMA chain walking, VIF and GIF decoding, GS emulation and VU execution or replay.
3. **Animation.** Use Xbox GPU shaders for skeletal transformation and lighting. Preserve original animation timing and pose behavior.
4. **Four-player rendering.** Share scene preparation, animation and visibility work across views. Preserve each player's camera, visible objects, effects and HUD.
5. **Textures.** Preconvert textures into GPU-ready Xbox formats during installation. Preserve appearance, filtering and transparency.
6. **Audio.** Use native Xbox playback and hardware mixing. Convert assets ahead of time as needed while preserving timing, effects and sound.
7. **Game logic.** Replace translated execution paths with native Xbox code. Preserve the game's rules and behavior without dependence on PS2 processor state, instruction emulation or translated dispatch.

Design memory residency and streaming for shared 64 MiB RAM across all seven areas. Include any required format conversions in the installer. Only the installer and offline tools may target the host.

## Mandatory priority order

**Priority 1 is rendering submission in busy four-player gameplay.** Use the measured subsystems below in table order to schedule the rewrite. The seven replacements above define its scope. The indented rows break down the rendering work.

| Measured subsystem | Average | Inventory coverage |
|---|---:|---|
| Rendering submission | 47.92 ms | Missing |
| ↳ Command traversal | 20.61 ms | Missing |
| ↳ CPU preparation | 14.10 ms | Missing |
| ↳ NV2A backend | 13.21 ms | Missing |
| ↳ Transform processing | 11.44 ms | Missing |
| Prop processing, combined | 11.11 ms | Missing |
| Graphics preparation | 8.66 ms | Missing |
| Player processing | 4.76 ms | Missing |
| Audio | 3.87 ms | Partial |
| GPU waiting | 0.003 ms | Overprioritized |

The third column records coverage in the earlier proposed blocker inventory only. It says nothing about which native systems are implemented. Use the first two columns for priorities.

The source is the local Xbox capture `work/bench/hw10/report.txt`. Its 1,118 distinct displayed intervals averaged 80.823 ms (12.373 FPS), with a worst interval of 400.419 ms. All 1,118 exceeded 33.33 ms. The measured average would need to fall by 47.49 ms to reach 30 FPS and 64.16 ms to reach 60 FPS. The 30 FPS floor applies to every gameplay frame in every mode, including spikes.

Timings overlap. Traversal, CPU preparation and the NV2A backend are inside submission. Transform processing is inside the backend. Combined prop time is 6.638 ms before plus 4.467 ms after. Never sum the table or claim these costs as savings. This capture cannot establish current native performance.

### Current focus and decision rule

Read this file at the start of each cycle, after a context reset and **at the end of every turn**. Review current source and measurements. Identify the highest table row with remaining architectural work. Trace what still repeats per camera, part or draw after shared scene preparation. State the evidence, expected recovery or uncertainty, and the architectural replacement. Before advancing, identify what the native code has already replaced and what remains unverified. Never credit removed work twice.

Do not invent a competing priority list. An exception requires a specific failure demonstrated by source, asset data or an existing capture that prevents the current table work from running on the stock 64 MiB Xbox. Record the failure, evidence, affected path and resolution here, then return to that row. Speculative hangs, budget ceilings and unverified compatibility alone do not qualify. No such exception is currently established.

Protect the 30 FPS floor first and target sustained 60 FPS throughout. Defer isolated mode scripts, individual animation variants, menus and other fidelity details until the measured architectural work is written. Complete all remaining behavior before testing.

Report progress by subsystem, distinguishing written code from verified results. Use existing evidence and source inspection until the entire rewrite is written. Uncertainty does not authorize a profiling run.

## Scope and verification

Before each rewrite cycle, use existing evidence to identify the subsystem being replaced, estimate the frame time it can recover and explain how its PS2 dependency will be removed. If a proposed change only makes the old path faster, do not pursue it. Do not substitute incremental optimization cycles for the rewrite.

Complete the entire rewrite before testing. Each new build must contain concrete fixes and diagnostics for remaining questions. No exploratory runs or A/B cycles. Follow the user's hardware access and run limits. Measure distinct displayed game frames and report frame times, FPS and floor violations. Verify actual visuals, audio, controls and gameplay before claiming completion.
