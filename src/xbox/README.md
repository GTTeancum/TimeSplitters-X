# TimeSplitters-X on original Xbox

## Requirements

- An original Xbox with 64 MB of RAM and a dashboard that can launch homebrew.
- A dump of your own TimeSplitters USA v2.00 disc, either the raw BIN or the 2048-byte sector ISO.
- [nxdk](https://github.com/XboxDev/nxdk), an MSYS2 CLANG64 shell with Clang, LLD and GNU Make, and Python 3.11 or newer with NumPy and Pillow.

## Build the Xbox executable

From the repository root in a CLANG64 shell, set `NXDK_DIR` to the nxdk installation and build the hard drive target.

```sh
export NXDK_DIR=/c/nxdk
bash src/xbox/build.sh TS_XBOX60_HDD=1 "$PWD/build/xbox/iso/default.xbe"
```

The build produces `build/xbox/iso/default.xbe` and the Xbox dashboard metadata.

## Prepare the game folder

Run the installer from the repository root with the path to your disc dump.

```sh
python -I -B src/xbox/tools/install_xbox.py "/path/to/TimeSplitters.iso"
```

You can also run `Install-Xbox.cmd` with the image path. Both entry points default to `project/disc/TimeSplitters.iso` when you omit the path.

The installer verifies the image and extracted files, applies Xbox button prompts to a staging copy and generates `textures.xtp`. Your original image stays unchanged. The output folder is `build/xbox/install/TimeSplitters60/`. The installer stops if that folder already exists.

## Install on Xbox

1. Copy the entire prepared folder to a game directory on the Xbox hard drive, such as `F:\Games\TimeSplitters-X\`.
2. Check that `default.xbe`, the dashboard files, `ps2disc.iso`, `textures.xtp` and the `game-data` directory are together in that folder.
3. Launch `default.xbe` from the Xbox dashboard.

Keep your disc image, converted files and saves private.
