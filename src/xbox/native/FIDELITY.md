# Player experience audit

A normal build starts from the controller-driven title path. Only a separate
`HARNESS=1` build can read the measurement marker. Its scripted match skips
sign-in and setup. The previous 59.94 FPS results cover that match on build
26 only. They provide no evidence about the normal startup path.

## Open findings

| Area | Evidence and current gap | Acceptance check |
|---|---|---|
| Startup and menus | `title.cpp` selects three logo textures and a single setup list. `Menu::paint` in `hud.cpp` draws this replacement. The original frontEnd and makesignonmenu flows still need native equivalents. | Follow original boot, profile selection, player join, mode selection and setup through launch and return, including cancellation, backgrounds and sound. |
| Accidental launch | The setup loop accepted Start on any row. Build 27 removed that shortcut. The exact sequence encountered on hardware is unknown. | Repeated Start presses and controller reconnects must never bypass setup. |
| Dashboard reset | Build 27 checks both triggers, Back and Black on one physical controller before remapping. The title unwinds before requesting the dashboard. | Check from title, setup, gameplay and pause, including split inputs across controllers. Verify dashboard arrival and retained progress. |
| Controls | Build 29 uses the playerprefsNew defaults, independent sight axes, original analog quantization, weapon ordering and per-weapon zoom. Profile selection, customization and persistence remain open. | Compare every action, stick direction, dead zone, inversion, toggle, controller assignment and persisted profile with the original. |
| Weapon motion | Build 28 imports seven coefficients per fire mode and applies per-hand motion from playerFireShots and gunUpdateParts. No runtime verification yet. `actions.cpp` still transfers reload ammunition immediately. | Compare shot onset, return, alternating hands, muzzle timing, reload parts and sounds, aiming and switching at the same simulation ticks. |
| Pause and progression | Start currently toggles a pause state and Back can leave a match. The original pause menu and results flow require review. | Verify each mode, pause actions, score, unlocks, save and reload, mission transitions and return to menus. |
| Rendering and sound | Earlier captures and DirectSound counters cover a short scripted match. External audio, ordinary controller use and full scene fidelity remain unverified. | Check actual pictures and sound through normal play. Measure displayed intervals at 480p and 720p in busy four-player Tomb with six bots. |

Build 29 requires regenerated XLVE level files. XLVC lacks recoil and XLVD
lacks the weapon cycle and zoom limits. Keep the executable and its converted levels together.
