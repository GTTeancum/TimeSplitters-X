"""Verify the actual ZIP in a clean Windows folder with no external Python on PATH."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


def verify(archive, image, baseline, scratch):
    with tempfile.TemporaryDirectory(dir=scratch, prefix="Setup test ") as temp:
        root = Path(temp)
        exe = root / "TimeSplitters-X Setup.exe"
        with zipfile.ZipFile(archive) as package:
            assert package.testzip() is None
            assert not any("_internal" in p for p in package.namelist())
            assert package.read("default.xbe") == (baseline / "default.xbe").read_bytes()
            package.extract(exe.name, root)
        assert list(root.iterdir()) == [exe]
        env = {"SystemRoot": os.environ["SystemRoot"], "WINDIR": os.environ["WINDIR"],
               "PATH": os.path.join(os.environ["SystemRoot"], "System32")}
        for key in ("TEMP", "TMP", "TMPDIR", "USERPROFILE", "HOME", "APPDATA", "LOCALAPPDATA"):
            env[key] = temp

        def run(source, want):
            proc = subprocess.run([exe, "--check-setup", source, root], cwd=root,
                                  env=env, timeout=450, creationflags=subprocess.CREATE_NO_WINDOW)
            if proc.returncode != want:
                raise RuntimeError(f"Setup returned {proc.returncode}, expected {want}")

        output = root / "TimeSplitters-X"
        run(exe, 1)
        assert not output.exists()
        print("Standalone Tk setup rejected invalid input", flush=True)
        run(image, 0)
        print("Setup created the Xbox folder", flush=True)
        run(image, 1)
        print("Existing folder protected", flush=True)

        def hashes(folder):
            return {p.relative_to(folder): hashlib.sha256(p.read_bytes()).digest()
                    for p in folder.rglob("*") if p.is_file()}
        expected = hashes(baseline)
        assert len(expected) == 114 and hashes(output) == expected
        print("All 114 files matched the verified Xbox installation", flush=True)


if __name__ == "__main__":
    verify(*(Path(s).resolve() for s in sys.argv[1:]))
