# TimeSplitters-X

TimeSplitters for the **original Xbox**. Play through Story mode or bring up to four players into a split-screen Arcade match on a 64 MB console.

| Story · Tomb | Arcade · Character selection |
|:---:|:---:|
| ![Exploring the torchlit Tomb in Story mode](docs/screenshots/xbox-story-tomb.png) | ![Character selection on Xbox](docs/screenshots/xbox-character-select.png) |
| **Mission briefing** | **Xbox controller prompts** |
| ![Mission briefing](docs/screenshots/xbox-mission-briefing.png) | ![Load Sign Ons with Xbox button prompts](docs/screenshots/xbox-load-sign-ons-glyphs.png) |

## Getting started

This is a development build. Performance optimization is ongoing, particularly in four-player matches. The target is 60 FPS, with a minimum of 30 FPS in demanding scenes. Neither target is guaranteed in this build.

You need an original Xbox capable of launching homebrew and your own USA v2.00 TimeSplitters disc image. The installer verifies your image, prepares Xbox button prompts and converts textures for the NV2A. Game data and ready-to-play packages are excluded from this repository.

**[Build and install TimeSplitters-X](src/xbox/README.md)**

## Source

- [Xbox platform and renderer](src/xbox/) includes the NV2A shaders, audio, controller support and dashboard integration.
- [Game code](project/game/) handles game-specific logic and rendering.
- [Installation tools](src/xbox/tools/) prepare the files for the Xbox hard drive.

TimeSplitters-X is an unofficial fan project. TimeSplitters and its game content belong to their respective owners. The [PS2Recomp components](source/PS2Recomp/) carry their [own license](source/PS2Recomp/LICENSE).
