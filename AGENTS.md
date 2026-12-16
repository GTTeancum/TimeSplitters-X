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

Choose work by severity and expected impact on displayed frame time. The seven replacements above define scope. Use the following order to schedule them.

1. **Resolve blockers.** Address concrete risks that prevent the native game from running correctly on a stock 64 MiB Xbox, including memory exhaustion, corruption, hangs, and missing dependencies of the highest-impact rewrite.
2. **Protect the 30 FPS floor.** First address the largest remaining causes of frames exceeding 33.33 ms, including spikes. Start with busy four-player split screen. A faster average cannot excuse a floor violation in any mode.
3. **Reach sustained 60 FPS.** Close the remaining gap to 16.67 ms per displayed frame. Rank architectural replacements by recoverable milliseconds on the critical path, worst-frame impact, and how many modes and views benefit.
4. **Complete remaining fidelity and coverage work.** Finish mode-specific scripts, animation variants, menus, audio details, and other outstanding behavior before testing. Bring a detail forward only when it blocks higher-priority work or its absence would hide a significant part of the actual workload. Preserve visuals, audio, gameplay, controls, progression, and speed throughout.

### Current focus and decision rule

The existing busy four-player capture puts rendering first. Its 1,118 full-report intervals averaged 80.82 ms. Rendering submission occupied 47.92 ms, including 20.61 ms of traversal, 14.10 ms of CPU preparation, and 13.21 ms in the graphics backend. Transform work accounted for 11.44 ms inside that backend. These timings overlap. They describe the measured build and cannot establish savings or current native performance.

Start with the remaining native four-view transform and submission work. Trace what still repeats per camera, part, or draw after shared scene preparation. Then reassess shared simulation, visibility, memory traffic, streaming, and audio against the remaining risks. Do not credit work already removed a second time.

At the start of every cycle and after any context reset, read this section and review the current source and existing measurements. State the highest remaining risk, the evidence, the expected recovery or uncertainty, and the architectural change that addresses it. If changing focus, explain what closed or displaced the previous priority. Do not continue a subsystem merely because it was edited last. Defer isolated fidelity work with no demonstrated frame-time benefit while higher priorities remain open.

Report progress by subsystem, distinguishing written code from verified results. Use existing evidence and source inspection until the entire rewrite is written. Uncertainty does not authorize a profiling run.

## Scope and verification

Before each rewrite cycle, use existing evidence to identify the subsystem being replaced, estimate the frame time it can recover and explain how its PS2 dependency will be removed. If a proposed change only makes the old path faster, do not pursue it. Do not substitute incremental optimization cycles for the rewrite.

Complete the entire rewrite before testing. Each new build must contain concrete fixes and diagnostics for remaining questions. No exploratory runs or A/B cycles. Follow the user's hardware access and run limits. Measure distinct displayed game frames and report frame times, FPS and floor violations. Verify actual visuals, audio, controls and gameplay before claiming completion.
