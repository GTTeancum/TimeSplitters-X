"""Package the windowed player installer and the normal Xbox executable."""
import hashlib
import importlib.metadata
from pathlib import Path
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[3]
ENTRY = "TimeSplitters-X Setup"
README = r"""TimeSplitters-X v1.1 | Original Xbox

1. Extract the whole ZIP on your PC. Keep the _internal folder in place.
2. Double-click TimeSplitters-X Setup.exe.
3. Select your own USA v2.00 TimeSplitters ISO or BIN and a location
   with at least 3 GB free. Choose Create Xbox folder.
4. Click Show Xbox folder. Transfer the complete new TimeSplitters-X
   folder to F:\Games\ on your Xbox. Launch default.xbe from that folder.

The default.xbe beside Setup is the Xbox executable. It needs the files
created by Setup. When upgrading, transfer the entire new game folder.

Optional XBMC4Gamers artwork is a separate download. Copy the contents
of its XBMC4Gamers folder into the game folder alongside default.xbe.

Unofficial fan project. TimeSplitters belongs to its respective owners.
https://github.com/GTTeancum/TimeSplitters-X
"""


def build(folder):
    cmd = [sys.executable, "-I", "-B", "-m", "PyInstaller", "--noconfirm",
           "--windowed", "--onedir", "--noupx", "--name", ENTRY, "--workpath",
           str(folder/"work"), "--distpath", str(folder/"dist"), "--specpath",
           str(folder/"spec"), "--paths", "scripts"]
    for name in ("scipy", "matplotlib", "pytest", "IPython", "pandas", "cv2"):
        cmd.extend(["--exclude-module", name])
    for name, target in (("project/analysis/game-data-manifest.json", "project/analysis"),
                         ("src/xbox/assets/buttons/qpm", "src/xbox/assets/buttons/qpm"),
                         ("src/xbox/assets/*.xbx", "src/xbox/assets")):
        cmd.extend(["--add-data", f"{ROOT/name}:{target}"])
    subprocess.run(cmd + ["src/xbox/tools/player_setup.py"], cwd=ROOT, check=True)


def package(folder, xbe):
    app = folder / "dist" / ENTRY
    dest = folder / "TimeSplitters-X-v1.1.zip"
    binary = xbe.read_bytes()
    if b"TSX-NATIVE-323-MANUAL" not in binary:
        raise ValueError("Expected the v1.1 player build")
    with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("default.xbe", binary)
        z.write(app / (ENTRY + ".exe"), ENTRY + ".exe")
        z.writestr("README.txt", README.replace("\n", "\r\n"))
        for path in sorted((app / "_internal").rglob("*")):
            if path.is_file():
                z.write(path, path.relative_to(app).as_posix())
        z.write(Path(sys.base_prefix) / "LICENSE.txt", "_internal/licenses/Python.txt")
        for name in ("numpy", "pillow", "pyinstaller"):
            license_file = next(p for p in importlib.metadata.files(name)
                                if ".dist-info/" in str(p) and
                                p.name.upper() in ("LICENSE.TXT", "LICENSE", "COPYING.TXT"))
            z.write(license_file.locate(), "_internal/licenses/" + name + ".txt")
    with zipfile.ZipFile(dest) as z:
        if z.testzip() or z.read("default.xbe") != binary:
            raise ValueError("Package verification failed")
    print(dest, hashlib.sha256(dest.read_bytes()).hexdigest())


if __name__ == "__main__":
    out = ROOT / "build/xbox/native/v11/gui"
    out.mkdir(parents=True, exist_ok=True)
    build(out)
    package(out, ROOT / "build/xbox/native/default.xbe")
