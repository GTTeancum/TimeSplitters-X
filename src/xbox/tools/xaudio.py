"""Installer-only conversion of the verified disc's audio into Xbox PCM banks."""
from array import array
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import os
import struct
import sys


PREDICTORS = ((0, 0), (60, 0), (115, -52), (98, -55), (122, -60))
DELTAS = tuple(tuple(((n if n < 8 else n - 16) << 12) >> shift
                     for n in range(16)) for shift in range(13))


def decode(data, history):
    """Return signed samples, carrying the two previous samples across disk chunks."""
    one, two = history
    result = array("h")
    append = result.append
    if len(data) % 16:
        raise ValueError("Truncated audio block")
    for start in range(0, len(data), 16):
        header = data[start]
        shift = header & 15
        delta = DELTAS[shift if shift <= 12 else 9]
        a, b = PREDICTORS[min((header >> 4) & 7, 4)]
        for packed in data[start+2:start+16]:
            for n in (packed & 15, packed >> 4):
                v = delta[n] + ((a * one + b * two + 32) >> 6)
                two, one = one, -32768 if v < -32768 else 32767 if v > 32767 else v
                append(one)
    return result, (one, two)


def effects(path):
    with path.open("rb") as f:
        magic, table, size = struct.unpack("<4sII", f.read(12))
        if magic != b"P4CK" or size % 60:
            raise ValueError(f"Bad directory in {path.name}")
        f.seek(table)
        for raw, offset, length, flags in struct.iter_unpack("<48sIII", f.read(size)):
            key = raw.partition(b"\0")[0].decode("ascii").lower()
            if not key.endswith(".vag"):
                continue
            f.seek(offset)
            data = f.read(length)
            if (flags or len(data) != length or data[:4] != b"VAGp" or length < 64 or
                    length % 16 or struct.unpack_from(">I", data, 12)[0] != length-48):
                raise ValueError(f"Invalid effect {key}")
            yield key, data


def cues(executable):
    # The USA v2.00 sound table is indexed by game events. PAK order differs
    # after the frontend clips, and several cues use the same sample.
    data = executable.read_bytes()
    phoff, = struct.unpack_from("<I", data, 28)
    width, count = struct.unpack_from("<HH", data, 42)
    segments = [struct.unpack_from("<5I", data, phoff + width*i) for i in range(count)]

    def offset(address):
        for kind, pos, base, _, length in segments:
            if kind == 1 and base <= address < base + length:
                return pos + address - base
        raise ValueError("Missing sound metadata")

    for i in range(1215):
        pos = offset(0x31e180 + 36*i)
        name = offset(struct.unpack_from("<I", data, pos+4)[0])
        key = data[name:data.index(b"\0", name)].decode("ascii").lower()
        attack_shape = struct.unpack_from("<5H", data, pos+8)
        pitch, gain, flags = struct.unpack_from("<3H", data, pos+18)
        rate = (48000 * pitch + 2048) // 4096
        yield key.removeprefix("host0:"), rate, gain, flags, attack_shape


def bank(source, target):
    files = {}
    for archive in ("SFX.PAK", "FRONTEND.PAK"):
        for name, data in effects(source / "PAK" / archive):
            if files.setdefault(name, data) != data:
                raise ValueError(f"Conflicting sound data for {name}")
    rows = list(cues(source / "SLUS_200.90"))
    entry = struct.Struct("<4I7H2x")
    samples = {}
    with target.open("xb") as out:
        out.write(struct.pack("<4sIII", b"XSB1", len(rows), entry.size, 16))
        out.write(bytes(entry.size * len(rows)))
        index = []
        for name, rate, gain, flags, shape in rows:
            if name not in files:
                raise ValueError(f"Missing sound {name}")
            if name not in samples:
                raw = files[name][48:]
                loop = 0xffffffff
                for block, control in enumerate(raw[1::16]):
                    if control & 4:
                        loop = block * 28
                    if control & 1:
                        if not control & 2:
                            loop = 0xffffffff
                        raw = raw[:(block+1)*16]
                        break
                else:
                    raise ValueError(f"Missing end of sound {name}")
                pcm, _ = decode(raw, (0, 0))
                out.write(bytes(-out.tell() % 128))
                samples[name] = (out.tell(), len(pcm), loop)
                pcm.tofile(out)
            index.append(entry.pack(*samples[name], rate, gain, flags, *shape))
        out.seek(16)
        out.write(b"".join(index))


def track(paths):
    source, dest = paths
    total = source.stat().st_size
    if not total or total % 32:
        raise ValueError(f"Invalid stereo track {source}")
    left = right = (0, 0)
    with source.open("rb") as src, dest.open("xb") as out:
        out.write(struct.pack("<4sIII", b"XMU1", 44100, total//32*28, 2))
        while chunk := src.read(65536):
            # Both channels share the shortened last chunk. Keep the loop
            # sample-aligned even when the file ends between full sectors.
            half = len(chunk)//2
            l, left = decode(chunk[:half], left)
            r, right = decode(chunk[half:], right)
            stereo = array("h", [0]) * (2*len(l))
            stereo[::2], stereo[1::2] = l, r
            stereo.tofile(out)


def build(source, target):
    if sys.byteorder != "little" or array("h").itemsize != 2:
        raise ValueError("The installer needs little-endian 16-bit samples")
    bank(source, target / "effects.xsb")
    folder = target / "music"
    folder.mkdir()
    tracks = [(p, folder / (p.stem + ".xmu")) for p in sorted((source / "MUSIC").glob("*.MSC"))]
    if len(tracks) != 27:
        raise ValueError("Incomplete music selection")
    with ProcessPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
        for i, _ in enumerate(pool.map(track, tracks), 1):
            print(f"Converted music {i}/{len(tracks)}", flush=True)


if __name__ == "__main__":
    build(Path(sys.argv[1]), Path(sys.argv[2]))
