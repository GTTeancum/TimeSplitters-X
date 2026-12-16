"""Prepare a local Xbox HDD installation from a verified TimeSplitters disc."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build/xbox"
GAME = ROOT / "project"
TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "scripts"))
from prepare_game import BIN_SHA, ISO_SHA, sha


def image_to_iso(source, dest):
    digest = sha(source)
    if digest == ISO_SHA:
        shutil.copyfile(source, dest)
    elif digest == BIN_SHA:
        with source.open("rb") as src, dest.open("xb") as iso:
            while raw := src.read(2352):
                iso.write(raw[24:2072])
    else:
        raise ValueError("Expected the original USA v2.00 BIN or its 2048-byte sector ISO")
    if sha(dest) != ISO_SHA:
        raise ValueError("Data sector verification failed")


def extract(iso, target):
    records = json.loads((GAME / "analysis/game-data-manifest.json").read_text())
    with iso.open("rb") as src:
        for row in records:
            path = target / row["path"]
            if not path.resolve().is_relative_to(target.resolve()):
                raise ValueError("Unsafe file in asset manifest")
            path.parent.mkdir(exist_ok=True, parents=True)
            src.seek(row["lba"] * 2048)
            remaining = row["size"]
            with path.open("xb") as out:
                while remaining:
                    data = src.read(min(remaining, 1024 * 1024))
                    if not data:
                        raise EOFError(path.name)
                    out.write(data)
                    remaining -= len(data)
            if sha(path) != row["sha256"]:
                raise ValueError(f"Damaged asset {path.name}")
    print(f"Verified {len(records)} files from the original disc", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?", default=GAME / "disc/TimeSplitters.iso")
    args = parser.parse_args()
    if not BUILD.resolve().is_relative_to(ROOT):
        raise ValueError("Build directory outside repository")
    xbe = BUILD / "iso/default.xbe"
    flags = (BUILD / "gen/measure.flags").read_text().split()
    if "-DTS_XBOX60_HDD=1" not in flags or not xbe.is_file():
        raise ValueError("Build the Xbox HDD executable first")
    executable = xbe.read_bytes()
    if not all(path in executable for path in (b"D:\\geometry.xms", b"D:\\textures.xtn",
                                                b"D:\\effects.xsb", b"D:\\music\\", b"D:\\motion.xan",
                                                b"D:\\levels\\", b"D:\\roster.xrc")):
        raise ValueError("The executable lacks support for the native Xbox asset set")
    if "-DTS_XBOX60_QA=1" in flags:
        print("This executable includes Xbox diagnostics.", flush=True)
    if not args.image.is_file():
        raise FileNotFoundError(args.image)
    destination = BUILD / "install/TimeSplitters60"
    if not destination.parent.resolve().is_relative_to(BUILD.resolve()):
        raise ValueError("Install folder outside build directory")
    if os.path.lexists(destination):
        raise FileExistsError(f"Existing install preserved at {destination}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent, prefix="convert-") as temp:
        stage = Path(temp) / destination.name
        stage.mkdir()
        iso = Path(temp) / "input.iso"
        source = Path(temp) / "game-data"
        image_to_iso(args.image, iso)
        extract(iso, source)
        pack = stage / "textures.xtn"
        env = dict(os.environ, TEMP=temp, TMP=temp, TMPDIR=temp, HOME=temp, USERPROFILE=temp,
                   LOCALAPPDATA=temp, APPDATA=temp, XDG_CACHE_HOME=temp)
        # Bake controller glyphs into the native art without editing the source.
        misc = source / "PAK/MISC.PAK"
        subprocess.run([sys.executable, "-I", "-B", str(TOOLS / "xboxglyphs.py"), "patch", str(misc)],
                       cwd=ROOT, env=env, check=True)
        subprocess.run([sys.executable, "-I", "-B", str(TOOLS / "xtpbuild.py"),
                        str(misc), str(pack), "--native"],
                       cwd=ROOT, env=env, check=True)
        with pack.open("rb") as src:
            if src.read(4) != b"XTN1" or pack.stat().st_size < 2048:
                raise ValueError("Invalid Xbox texture pack")
        subprocess.run([sys.executable, "-I", "-B", str(TOOLS / "xmesh.py"),
                        str(source / "PAK"), str(stage / "geometry.xms")],
                       cwd=ROOT, env=env, check=True)
        subprocess.run([sys.executable, "-I", "-B", str(TOOLS / "xaudio.py"),
                        str(source), str(stage)], cwd=ROOT, env=env, check=True)
        subprocess.run([sys.executable, "-I", "-B", str(TOOLS / "xanim.py"),
                        str(source), str(stage / "motion.xan")], cwd=ROOT, env=env, check=True)
        subprocess.run([sys.executable, "-I", "-B", str(TOOLS / "xlevel.py"),
                        str(source), str(stage / "levels")], cwd=ROOT, env=env, check=True)
        for src in [xbe, *(ROOT / "src/xbox/assets" / name for name in
                           ("TitleMeta.xbx", "TitleImage.xbx", "SaveImage.xbx"))]:
            dst = stage / src.name
            shutil.copyfile(src, dst)
            if sha(dst) != sha(src):
                raise ValueError(f"Copy failed for {src.name}")
        stage.rename(destination)
    print(f"Xbox HDD files prepared in {destination}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, EOFError, subprocess.CalledProcessError) as exc:
        raise SystemExit(f"Install failed. {exc}")
