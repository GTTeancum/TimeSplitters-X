# TimeSplitters-X for original Xbox

The native engine is in development. Hardware verification of gameplay, sound, visuals and frame pacing is pending. The target is sustained 60 FPS with a 30 FPS floor on a 64 MiB console.

## Build the title

Use an MSYS2 CLANG64 shell with Clang, LLD, GNU Make, a prepared nxdk toolchain and the original Xbox SDK audio libraries. The build expects nxdk at `/c/nxdk` and looks for `dsound.lib` and `libcmt.lib` in `C:/XDK/Xbox/lib`. Set `NXDK_DIR` and `XDK_LIB_DIR` if needed. Keep the SDK and its libraries private.

From the repository root run

```sh
bash src/xbox/build.sh
```

The script invokes [the native Makefile](native/Makefile) and produces `build/xbox/native/default.xbe`. The dashboard title ID is `0x54530001`.

## Prepare an Xbox hard drive folder

Use Python 3.11 or newer with NumPy and Pillow installed in the interpreter environment. The installer uses isolated mode, so user-site packages are unavailable. Supply your own USA v2.00 disc dump as a raw BIN or a 2048-byte sector ISO.

```bat
Install-Xbox.cmd "path\to\TimeSplitters.iso"
```

Alternatively, run the converter directly from the repository root.

```sh
python -I -B src/xbox/tools/install_xbox.py "path/to/TimeSplitters.iso"
```

Both commands default to `project/disc/TimeSplitters.iso`. The installer verifies the image, extracts assets to a private staging folder, applies Xbox button prompts to the staged copy and converts the assets for the native engine. The original image stays unchanged.

The output is `build/xbox/install/TimeSplitters-X/`. An existing output folder is preserved. Use a fresh destination by renaming the previous folder before installing again. Keep the XBE and converted data together as a matching set.

## Console layout

The prepared folder contains `default.xbe`, the dashboard files, `geometry.xms`, `textures.xtn`, `roster.xrc`, `motion.xan`, `effects.xsb`, `levels/` and `music/`. The installer does not connect to a console. The intended installation location is `F:\Games\TimeSplitters-X\`. Story progress uses two alternating files under `E:\UDATA\54530001\`.

Keep your disc image, converted files and saves private.
