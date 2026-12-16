"""Pack original keys by frame, sharing static components across the clip."""
from pathlib import Path
import math
import struct
import sys


def bindings(image):
    # The verified USA disc embeds ID/name pairs at fixed registration sites.
    # Read only the constants at installation. Two pairs share a name each.
    data = image.read_bytes()
    ph, = struct.unpack_from("<I", data, 28)
    stride, count = struct.unpack_from("<HH", data, 42)
    segments = [struct.unpack_from("<5I", data, ph+i*stride) for i in range(count)]

    def offset(address):
        for kind, start, base, _, size in segments:
            if kind == 1 and base <= address < base+size:
                return start+address-base
        raise ValueError("Animation registration outside image")

    result = {}
    shared = {0x2175c4: (90, 0x39cfa0), 0x2175e0: (112, 0x39cfa0),
              0x217664: (200, 0x39d0c0), 0x217680: (222, 0x39d0c0)}
    for site in range(0x215d38, 0x219a48, 4):
        high, index, tag, low = struct.unpack_from("<4I", data, offset(site-8))
        if tag != 0x0c0851f8:
            continue
        if site in shared:
            index, address = shared[site]
        else:
            if (high >> 16, index >> 16, low >> 16) != (0x3c04, 0x2405, 0x2484):
                raise ValueError("Unknown animation binding")
            address = (high << 16 & 0xffffffff) + ((low & 65535) ^ 32768) - 32768
            index &= 65535
        start = offset(address)
        name = data[start:data.index(b"\0", start)].lower().removeprefix(b"host0:")
        if index in result or not name.startswith(b"anim/"):
            raise ValueError("Invalid animation registration")
        result[index] = name
    if len(result) != 702:
        raise ValueError("Incomplete animation table")
    return result


def character_bounds(positions):
    # The 18 animated channels are in hierarchy order. The Xbox mesh loader
    # checks this topology before using the clip's reach for visibility.
    parents = (-1, 0, 1, 2, 3, 4, 5, 2, 7, 8, 9, 2, 0, 12, 13, 0, 15, 16)
    if len(positions) < len(parents):
        return (0., 0., 0.)  # Non-character animation.
    # A rotation preserves length. The sum along each path bounds its tip
    # between keys too, since translation interpolation is a convex blend.
    reach = [0.]
    for channel, parent in enumerate(parents[1:], 1):
        reach.append(reach[parent] + max(math.hypot(*p) for p in positions[channel]))
    heights = [p[1] for p in positions[0]]
    return min(heights), max(heights), max(reach)


def clip(raw):
    ticks, keys, bones, properties = struct.unpack_from("<4I", raw)
    if not keys or not 1 <= bones <= 24 or struct.unpack_from("<I", raw, 28)[0] != bones:
        raise ValueError("Invalid animation dimensions")
    times = struct.unpack_from(f"<{keys}I", raw, 48)
    if times[0] or times[-1]+1 != ticks or sorted(set(times)) != list(times):
        raise ValueError("Invalid animation timeline")
    table = 48 + ((4*keys+15) & ~15)
    at = table+32*bones
    fixed, tracks = bytearray(), bytearray()
    frames = [bytearray() for _ in times]
    positions = [[] for _ in range(bones)]
    for bone in range(bones):
        index, kind, n = struct.unpack_from("<II4xI", raw, table+32*bone)
        if index != bone or n != keys or kind not in (0, 2, 4, 8):
            raise ValueError("Unsupported animation channel")
        size = {0: 28, 2: 12+16*n, 4: 16+12*n, 8: 28*n}[kind]
        if at+size > len(raw):
            raise ValueError("Short animation channel")
        # Components have offsets within either the shared block or a frame.
        # No split-channel decoding or pointer repair on the console.
        for rotation, width in ((False, 12), (True, 16)):
            dynamic = kind == 8 or kind == (2 if rotation else 4)
            target = frames if dynamic else [fixed]
            tracks.extend(struct.pack("<H", len(target[0]) | (0x8000 if dynamic else 0)))
            for i, block in enumerate(target):
                if kind == 8:
                    p = at+28*i+(12 if rotation else 0)
                elif rotation:
                    p = at+12+16*i
                else:
                    p = at+(16+12*i if i else 0)
                if not rotation:
                    xyz = struct.unpack_from("<3f", raw, p)
                    if not all(map(math.isfinite, xyz)):
                        raise ValueError("Non-finite joint translation")
                    positions[bone].append(xyz)
                block.extend(raw[p:p+width])
        at += (size+15) & ~15
    return (struct.pack("<4I3f", bones, keys, properties, len(fixed),
                        *character_bounds(positions)) + tracks +
            struct.pack(f"<{keys}f", *(tick/60 for tick in times)) + fixed + b"".join(frames))


def build(source, destination):
    names = bindings(source / "SLUS_200.90")
    clips = {}
    for archive in ("ANIM", "FRONTEND"):
        with (source / "PAK" / (archive + ".PAK")).open("rb") as f:
            magic, offset, size = struct.unpack("<4sII", f.read(12))
            if magic != b"P4CK" or size % 60:
                raise ValueError("Invalid animation directory")
            f.seek(offset)
            for raw, start, length, flags in struct.iter_unpack("<48sIII", f.read(size)):
                name = raw.partition(b"\0")[0].lower()
                if not name.startswith(b"anim/"):
                    continue
                f.seek(start)
                data = f.read(length)
                if flags or len(data) != length or clips.setdefault(name, data) != data:
                    raise ValueError(f"Invalid animation {name}")
    # Reserve separate IDs for the two bind poses and unregistered assets.
    extras = sorted(set(clips)-set(names.values()))
    for i, name in enumerate(extras):
        names[1024+i] = name
    with destination.open("xb") as out:
        out.write(struct.pack("<4sIII", b"XAN2", len(names), 64, 16))
        out.write(bytes(64*len(names)))
        locations, rows = {}, []
        for index, name in sorted(names.items()):
            if name not in clips or len(name)>51:
                raise ValueError(f"Missing or invalid animation {name}")
            if name not in locations:
                block = clip(clips[name])
                out.write(bytes(-out.tell() % 64))
                locations[name] = (out.tell(), len(block))
                out.write(block)
            rows.append(struct.pack("<3I52s", index, *locations[name], name))
        out.seek(16)
        out.write(b"".join(rows))


if __name__ == "__main__":
    build(Path(sys.argv[1]), Path(sys.argv[2]))
