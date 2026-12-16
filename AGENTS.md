# TimeSplitters-X project rules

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

## Scope and verification

Before each rewrite cycle, use existing evidence to identify the subsystem being replaced, estimate the frame time it can recover and explain how its PS2 dependency will be removed. If a proposed change only makes the old path faster, do not pursue it. Do not substitute incremental optimization cycles for the rewrite.

Complete the entire rewrite before testing. Each new build must contain concrete fixes and diagnostics for remaining questions. No exploratory runs or A/B cycles. Follow the user's hardware access and run limits. Measure distinct displayed game frames and report frame times, FPS and floor violations. Verify actual visuals, audio, controls and gameplay before claiming completion.
