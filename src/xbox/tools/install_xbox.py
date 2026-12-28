"""Prepare a local Xbox HDD installation from a verified TimeSplitters disc."""
import argparse
import importlib.util
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(sys._MEIPASS) if getattr(sys, "frozen", False) else Path(__file__).resolve().parents[3]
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


def header(path, layout, magic):
    with path.open("rb") as src:
        raw = src.read(struct.calcsize(layout))
    if len(raw) != struct.calcsize(layout) or raw[:4] != magic:
        raise ValueError(f"Missing or incompatible {path.name} header")
    return struct.unpack(layout, raw)[1:]


def check_tile_graphs(src, entries, sizes, routes):
    for tile in range(21):
        count, = struct.unpack_from("<I", routes, 4+44*tile)
        doors = []
        for i in range(count):
            side, x, z, floor, span = struct.unpack_from("<5B", routes, 8+44*tile+5*i)
            nx, nz = ((0, 1), (-1, 0), (0, -1), (1, 0))[side-1]
            width = (5*span-1) / 2
            cx, cz = 5*x+2.5*span*abs(nz), 5*z+2.5*span*abs(nx)
            doors.append((nx, 0, nz, cx-width*abs(nz), 4*floor, cz-width*abs(nx),
                          cx+width*abs(nz), 4*floor+3, cz+width*abs(nx)))
        for theme in range(1, 6):
            name = f"ob/tile{theme}_{tile+1}/tile{theme}_{tile+1}.raw".encode()
            if (name, 0) not in sizes or (name, 0xffffffff) not in entries:
                raise ValueError(f"Missing room graph or collision for {name}")
            src.seek(entries[name, 0])
            graph = src.read(sizes[name, 0])
            magic, rooms, links, portals = struct.unpack_from("<4s3I", graph)
            start = 48+32*rooms+4*links
            if (magic != b"XRG3" or not 1 <= rooms <= 32 or not 1 <= portals <= 128
                    or start+52*portals > len(graph)
                    or any((name, r+1) not in entries for r in range(rooms))):
                raise ValueError(f"Invalid room data for {name}")
            seals = 0
            for room in range(1, rooms+1):
                src.seek(entries[name, room])
                parts, joints, lit, draws, vb, size, ib, length = struct.unpack("<8I", src.read(32))
                if (not 1 <= parts <= 65535 or joints or lit or draws > 65535
                        or 32+16*parts+32*draws > vb or vb+size > ib
                        or ib+length != sizes[name, room]):
                    raise ValueError(f"Invalid tile room {room} for {name}")
                src.seek(16*parts, 1)
                pool = end = glass = 0
                for _ in range(draws):
                    tag, offset, n, shader, layer = struct.unpack("<12xII4xH2xBB2x", src.read(32))
                    if shader != 1 or not n or layer > 1:
                        raise ValueError(f"Expected native tile geometry for {name}")
                    if tag & 0x80000000:
                        if (tag >> 24 & 127) > 34 or tag & 0xffff or offset or pool not in (0, n) or glass:
                            raise ValueError(f"Invalid tile vertex pool for {name}")
                        pool = n
                        seals |= (tag >> 16) & 255
                    else:
                        glass += 1
                        if tag != glass or offset < end or n % 4 or layer != 1:
                            raise ValueError(f"Invalid tile glass for {name}")
                    end = offset+28*n
                if end != size:
                    raise ValueError(f"Invalid tile vertex extent for {name}")
            if seals != (1 << count)-1:
                raise ValueError(f"Incomplete tile seals for {name}")
            pending = doors.copy()
            for index in range(portals):
                a, b, nx, ny, nz, _, n, _, *bounds = struct.unpack_from(
                    "<ii3fIHH6f", graph, start+52*index)
                if a != -1:
                    continue
                face = (nx, ny, nz, *bounds)
                # Each half of a join must stay within half the runtime tolerance.
                match = next((door for door in pending if all(
                    abs(p-q) < .005 for p, q in zip(face, door))), None)
                if not match or n != 4 or not 1 <= b <= rooms:
                    raise ValueError(f"Unexpected external portal for {name}")
                pending.remove(match)
            if pending:
                raise ValueError(f"Missing doorway for {name}")
            src.seek(entries[name, 0xffffffff])
            data = src.read(sizes[name, 0xffffffff])
            tag, n, floors, walls, points, ground, barriers = struct.unpack_from("<4s6I", data)
            start = 28+36*(ground+barriers)
            split = start+28*floors
            end = split+28*walls
            if (tag != b"XCL2" or n != rooms or not ground or not floors
                    or end+8*points != len(data) or len(data) > 1024*1024):
                raise ValueError(f"Invalid tile collision for {name}")
            for first, vertices, mask, ny in struct.iter_unpack("<IHH8xf8x", data[start:split]):
                if mask or vertices < 3 or first+vertices > points or not ny:
                    raise ValueError(f"Invalid tile floor for {name}")
            for mask, x, z, u, v, low, high in struct.iter_unpack("<H2x6f", data[split:end]):
                if mask >= 1 << count or (x, z) == (u, v) or high < low:
                    raise ValueError(f"Invalid tile wall for {name}")


def check_install(stage):
    """Check the cross-file references the title needs before publishing."""
    levels = stage / "levels"
    music = stage / "music"
    play = (levels / "mapplay.xmp").read_bytes()
    if (len(play) != 18368 or struct.unpack_from("<4s2f15I", play) !=
            (b"XMP4", .5, 1., 324, 333, 335, 334, 337, 240, 356, 354, 358, 358, 241, 357, 355, 359, 359)):
        raise ValueError("Invalid MapMaker pickup rules")
    points = {}
    with (levels / "mapitems.xmi").open("rb") as catalog:
        if catalog.read(4) != b"XMI1":
            raise ValueError("Missing MapMaker placement catalog")
        limits = struct.unpack("<10I", catalog.read(40))
        groups = []
        models = [-1]*5+[-6, -7, -8, -9, -1, -2, -3, -4, -5, -34, -34, -30, -31, -32, -33]
        for expected in models:
            name, group, _, model = struct.unpack("<24sIIi", catalog.read(36))
            if not name[0] or name[-1] or group >= 10 or model != expected:
                raise ValueError("Invalid MapMaker item type")
            groups.append(group)
        for _ in range(5):
            name = catalog.read(24)
            if len(name) != 24 or not name[0] or name[-1]:
                raise ValueError("Invalid tile set name")
        tunes = set()
        for _ in range(24):
            tune, name = struct.unpack("<I24s", catalog.read(28))
            if not name[0] or name[-1] or tune in tunes:
                raise ValueError("Invalid MapMaker music")
            if tune and not (music / f"{1000+tune}.xmu").is_file():
                raise ValueError("Missing MapMaker music track")
            tunes.add(tune)
        if not set(range(6)).issubset(tunes):
            raise ValueError("Missing MapMaker default music choices")
        total = 0
        for theme in range(5):
            for tile in range(21):
                n, = struct.unpack("<I", catalog.read(4))
                total += n
                if not 1 <= n <= 64 or total > 2048:
                    raise ValueError("Invalid placement count")
                refs = set()
                for _ in range(n):
                    ref, x, y, z, yaw = struct.unpack("<I4f", catalog.read(20))
                    if ref in refs or ref > 65535 or not (0 <= x <= 45 and 0 <= z <= 45
                                                           and -1 <= y < 11.5 and -360 <= yaw <= 360):
                        raise ValueError("Invalid item placement point")
                    refs.add(ref)
                points[theme, tile] = refs
        if catalog.read(1):
            raise ValueError("Unexpected placement data")
    routes = (levels / "maproutes.xmr").read_bytes()
    if routes[:4] != b"XMR1" or len(routes) < 1768:
        raise ValueError("Missing route catalog")
    end = 1768
    for tile in range(21):
        doors, = struct.unpack_from("<I", routes, 4+44*tile)
        if not 1 <= doors <= 8:
            raise ValueError("Invalid tile door count")
        for i in range(doors):
            side, x, z, floor, span = struct.unpack_from("<5B", routes, 8+44*tile+5*i)
            if not 1 <= side <= 4 or max(x, z) > 9 or floor > 2 or span not in (1, 3):
                raise ValueError("Invalid tile doorway")
        for theme in range(5):
            offset, nodes, links = struct.unpack_from("<IHH", routes, 928+8*(theme*21+tile))
            start = 1768+offset
            edges = start+24*nodes
            stop = edges+6*links
            end = max(end, stop)
            if not 0 < nodes <= 256 or links > 512 or stop > len(routes):
                raise ValueError("Truncated MapMaker navigation")
            refs = set()
            for ref, flags, group, mask, x, y, z, yaw in struct.iter_unpack(
                    "<HBBH2x4f", routes[start:edges]):
                if mask >= 1 << doors or (mask and yaw not in (0, 90, 180, 270)):
                    raise ValueError("Invalid doorway waypoint")
                if flags & 16:
                    refs.add(ref)
            if refs != points[theme, tile]:
                raise ValueError("MapMaker item and route tables disagree")
            for a, b, flags in struct.iter_unpack("<3H", routes[edges:stop]):
                if max(a, b) >= nodes or flags not in (1, 3):
                    raise ValueError("Invalid tile navigation link")
    if end != len(routes):
        raise ValueError("Unexpected route data")
    with (levels / "maps.xmm").open("rb") as maps:
        if maps.read(12) != struct.pack("<4sII", b"XMM2", 21, 10):
            raise ValueError("Missing MapMaker catalog")
        if not all(0 < n <= 5000 for n in struct.unpack("<21H", maps.read(42))):
            raise ValueError("Invalid MapMaker tile costs")
        for _ in range(84):
            w, d, h, cells = struct.unpack("<3B243s", maps.read(246))
            if not (1 <= w <= 9 and 1 <= d <= 9 and 1 <= h <= 3) or any(cells[w*d*h:]):
                raise ValueError("Invalid rotated tile")
        for _ in range(10):
            name, _, modes, theme, tune, count, items = struct.unpack("<32s128sI4H", maps.read(172))
            if not name[0] or name[-1] or not 0 < count <= 220 or items > 2048:
                raise ValueError("Invalid built-in map")
            if theme >= 5 or tune not in tunes:
                raise ValueError("Invalid map settings")
            total = 0
            spans = []
            for _ in range(count):
                x, y, z, tile, rot, pulse, phase, _, start, n, _ = struct.unpack("<3b5BHHI", maps.read(16))
                if tile >= 21 or rot >= 4 or pulse > 14 or phase > 11 or start != total:
                    raise ValueError("Invalid MapMaker placement")
                spans.append((tile, start, n))
                total += n
            data = maps.read(4*items)
            if total != items or len(data) != 4*items:
                raise ValueError("Incomplete MapMaker item list")
            placements = list(struct.iter_unpack("<hH", data))
            kinds = [kind for kind, _ in placements]
            if any(not 0 <= k < 20 for k in kinds):
                raise ValueError("Invalid item type")
            for tile, start, n in spans:
                refs = {ref for _, ref in placements[start:start+n]}
                if len(refs) != n or not refs <= points[theme, tile]:
                    raise ValueError("Missing or duplicate item point")
            used = [groups[k] for k in kinds]
            if any(used.count(i) > limit for i, limit in enumerate(limits)):
                raise ValueError("MapMaker item limit exceeded")
            teams = sum(i in kinds and i+4 in kinds for i in range(1, 5))
            expected = 4 | (kinds.count(14) == 1) | (2 if teams >= 2 else 0)
            if teams >= 2 and 15 in kinds:
                expected |= 16
            if modes != expected:
                raise ValueError("MapMaker mode flags disagree with placed items")
        if maps.read(1):
            raise ValueError("Unexpected MapMaker data")
    for path in music.glob("*.xmu"):
        rate, samples, channels = header(path, "<4sIII", b"XMU1")
        if (rate, channels) != (44100, 2) or not samples or path.stat().st_size != 16+4*samples:
            raise ValueError(f"Invalid converted track {path.name}")
    if len(list(music.glob("*.xmu"))) != 27:
        raise ValueError("Missing converted music")
    if header(stage / "effects.xsb", "<4sIII", b"XSB1") != (1215, 32, 16):
        raise ValueError("Invalid sound bank directory")
    clips, stride, start = header(stage / "motion.xan", "<4sIII", b"XAN2")
    if not clips or (stride, start) != (64, 16):
        raise ValueError("Invalid motion directory")
    roster = stage / "roster.xrc"
    if header(roster, "<4sI", b"XRC1") != (80,) or roster.stat().st_size != 8+80*56:
        raise ValueError("Invalid character roster")
    # The startup path runs before a level can report a missing texture.
    pack = stage / "textures.xtn"
    ids, named, pages = header(pack, "<4sIII", b"XTN1")
    if not (0 < ids <= 65535 and 0 < named <= 4096 and 0 < pages <= 256):
        raise ValueError("Invalid texture directory")
    with pack.open("rb") as src:
        src.seek(16+ids*20)
        entries = src.read(named*20)
        names = src.read(named*48)
    if len(names) != named*48:
        raise ValueError("Truncated texture directory")
    textures = {key.rstrip(b"\0"): struct.unpack_from("<4H", entries, i*20+8)
                for i, (key,) in enumerate(struct.iter_unpack("<48s", names))}
    if textures.get(b"textures/misc/ellipse2_col_128x64c.qpm") != (128, 64, 128, 64):
        raise ValueError("Missing gun spark texture")
    for name, width, height in (("glow_004b", 128, 64), ("explo_02b", 128, 64),
                                ("star", 64, 64), ("star2", 32, 32), ("glow_128", 128, 128)):
        if textures.get(f"textures/misc/{name}.qpm".encode()) != (width, height, width, height):
            raise ValueError(f"Missing or malformed particle texture {name}")
    if textures.get(b"textures/misc/blood.qpm") != (64, 64, 64, 64):
        raise ValueError("Missing or malformed damage overlay")
    for icon in ("icon", "artifact", "cashbag", "bones", "eyeofra", "lobster",
                 "spaceways", "minidisc", "cyberbrain"):
        if textures.get(f"textures/misc/bag_{icon}.qpm".encode()) != (64, 64, 64, 64):
            raise ValueError(f"Missing or malformed objective icon {icon}")
    if textures.get(b"textures/misc/mm_edge.qpm") != (24, 24, 32, 32):
        raise ValueError("Invalid sign-on window border")
    for number in range(1, 5):
        if textures.get(f"textures/misc/mm_button{number:02}.qpm".encode()) != (24, 24, 32, 32):
            raise ValueError(f"Invalid Xbox button glyph {number}")
    for cursor, w, h in ((13, 32, 32), (4, 16, 16), (6, 16, 16), (7, 16, 16),
                         (18, 16, 8), (19, 32, 32), (20, 32, 32),
                         (23, 16, 16), (24, 16, 16), (37, 16, 16)):
        if textures.get(f"textures/misc/mm_cursor{cursor}.qpm".encode()) != (w, h, w, h):
            raise ValueError(f"Invalid bot editor cursor {cursor}")
    for asset in ("font07", "font09", "logoglow", "logoback", "logo10", "logotop1",
                  "itckabelfont", "newsfont", "mm_cursor21", "mm_cursor22", "tunnel", "tunnel2", "tunnel3",
                  "logotop2", "clouds", "back1", "loading1b", "loading2b", "loading3b"):
        key = f"textures/misc/{asset}.qpm".encode()
        if key not in textures or not all(textures[key]):
            raise ValueError(f"Missing front-end texture {asset}")
        if asset.startswith("mm_cursor") and textures[key] != (32, 16, 32, 16):
            raise ValueError(f"Unexpected selector texture size for {asset}")
        if asset.startswith("loading"):
            height = 64 if asset == "loading3b" else 128
            if textures[key] != (512, height, 512, height):
                raise ValueError(f"Unexpected loading texture size for {asset}")
    for name in (b"paintball_splat_white", b"paintball_splat_white2"):
        key = b"textures/misc/" + name + b".qpm"
        if key not in textures or not all(textures[key]):
            raise ValueError("Missing Paintball impact texture")
    for index in range(1, 8):
        clip = (levels / f"demo{index}.xdm").read_bytes()
        magic, ticks, level, mode, bots, actor, cast = struct.unpack_from("<4sI4B5s", clip)
        if (magic != b"XDM2" or not 3600 <= ticks <= 3800 or len(clip) != 17+12*ticks or
                (mode, bots) not in ((7, 0), (3, 5)) or max(actor, *cast) >= 80 or
                not (levels / f"{'s' if mode == 7 else 'a'}{level}.xlv").is_file() or
                any(buttons & ~0x80e1 or carry > 2 or (not carry and (not i or low))
                    for i, (buttons, carry, low) in enumerate(struct.iter_unpack("<H4xHI", clip[17:]))) or
                sum(carry != 0 for carry, in struct.iter_unpack("<6xH4x", clip[17:])) != 3600):
            raise ValueError("Invalid title recording")
    cheats = (levels / "cheats.xct").read_bytes()
    if len(cheats) != 604 or cheats[:4] != b"XCT1":
        raise ValueError("Invalid cheat directory")
    for modes, kind, key, diff, ticks, name in struct.iter_unpack("<4BI32s", cheats[4:]):
        if (modes not in (1, 3) or not name[0] or name[-1] or
                not (kind == 2 and key < 9 and diff < 3 and ticks or
                     kind == 6 and key < 27 and not diff and not ticks)):
            raise ValueError("Invalid cheat gate")
    front = levels / "front.xfe"
    tune, = header(front, "<4sI", b"XFE3")
    if front.stat().st_size != 2148 or not (music / f"{tune}.xmu").is_file():
        raise ValueError("Invalid front-end catalog")
    for line, in struct.iter_unpack("<128s", front.read_bytes()[1208:1848]):
        text, _, padding = line.partition(b"\0")
        if len(text) == 128 or any(padding) or any(c < 32 or c > 126 for c in text):
            raise ValueError("Invalid loading notice")
    for raw, scale, radius, tint in struct.iter_unpack("<48sffI", front.read_bytes()[1848:]):
        key = raw.rstrip(b"\0")
        if (textures.get(key) != (64, 64, 64, 64) or not -2 <= scale <= 2 or
                not 0 < radius <= 256 or tint & 0xff808080):
            raise ValueError("Invalid opening flare")
    credits = (levels / "credits.xcr").read_bytes()
    if len(credits) != 68+106*36 or credits[:4] != b"XCR1":
        raise ValueError("Invalid credit catalog")
    song, = struct.unpack_from("<I", credits, 4)
    if not 1001 <= song <= 1027 or not (music / f"{song}.xmu").is_file():
        raise ValueError("Missing credits music")
    offset = 0
    for start, count, ticks in struct.iter_unpack("<BBH", credits[8:68]):
        if start != offset or not 480 <= ticks <= 780:
            raise ValueError("Invalid credit page")
        offset += count
    if offset != 106:
        raise ValueError("Incomplete credits")
    for y, align, font, tint, raw in struct.iter_unpack("<4B32s", credits[68:]):
        line, end, padding = raw.partition(b"\0")
        if (y > 224 or align > 2 or font not in (2, 4) or tint > 1 or not line
                or not end or any(padding) or any(c < 32 or c > 126 for c in line)):
            raise ValueError("Invalid credit line")
    fonts = levels / "hud.xhf"
    header(fonts, "<4s", b"XHF2")
    if fonts.stat().st_size != 4+5*889:
        raise ValueError("Invalid HUD metrics")
    geometry = stage / "geometry.xms"
    count, offset, stride = header(geometry, "<4sIII", b"XMS4")
    if not count or stride != 64 or offset+count*stride != geometry.stat().st_size:
        raise ValueError("Invalid geometry directory")
    with geometry.open("rb") as src:
        src.seek(offset)
        entries = {}
        graph_sizes = {}
        for name, room, pos, size in struct.iter_unpack("<48sIII4x", src.read()):
            key = (name.rstrip(b"\0"), room)
            if key in entries or not size or pos % 2048 or pos+size > offset:
                raise ValueError(f"Invalid geometry entry {key}")
            entries[key] = pos
            if room in (0, 0xffffffff) or name.startswith(b"ob/tile"):
                graph_sizes[key] = size
        check_tile_graphs(src, entries, graph_sizes, routes)
        # specialfxPreload includes an empty particle anchor (295). Only
        # the other thirteen models are submitted as Xbox mesh instances.
        spawn = {"planetspawn": (1, 786, 0, [0])}
        for color in ("red", "yellow", "blue", "green"):
            spawn["rotatespawn"+color] = (2, 787, 0, [1])
            spawn["blastspawn"+color] = (3, 788, 0, [1, 2])
            spawn["ringspawn"+color] = (3, 789, 2, [1])
        with pack.open("rb") as art:
            for name, (parts, texture, shader, children) in spawn.items():
                key = (f"ob/spawnfx/{name}.raw".encode("ascii"), 0)
                if key not in entries or texture >= ids:
                    raise ValueError(f"Missing spawn assets for {name}")
                src.seek(entries[key])
                if struct.unpack("<4I", src.read(16)) != (parts, parts, 0, len(children)):
                    raise ValueError(f"Invalid spawn geometry for {name}")
                src.seek(entries[key]+32+parts*16)
                for child in children:
                    if struct.unpack("<I24xBBH", src.read(32)) != (texture, shader, 1, child):
                        raise ValueError(f"Invalid spawn draw for {name}")
                if name == "planetspawn":
                    # The shared fade packet draws one indexed cylinder with two endpoints.
                    src.seek(entries[key]+16)
                    vertices = struct.unpack("<I", src.read(4))[0]
                    src.seek(entries[key]+32+parts*16+16)
                    if struct.unpack("<I4xHH", src.read(12)) != (0, 24, 48):
                        raise ValueError("Invalid planet spawn vertex range")
                    src.seek(entries[key]+vertices)
                    if {y for y, in struct.iter_unpack("<4xf20x", src.read(24*28))} != {0., 4.}:
                        raise ValueError("Invalid planet spawn gradient endpoints")
                art.seek(16+20*texture)
                size, *dims = struct.unpack("<4xI4H4x", art.read(20))
                if not size or dims != [64, 64, 64, 64]:
                    raise ValueError(f"Invalid spawn texture for {name}")
        for name, in struct.iter_unpack("<48s", play[72:168]):
            if (name.rstrip(b"\0"), 0) not in entries:
                raise ValueError("Missing Virtual armour mesh")
        barrels = (levels / "barrels.xbr").read_bytes()
        if len(barrels) != 433 or any(v & ~6 for v in barrels[400:]) or barrels[:4] != b"XBR2":
            raise ValueError("Invalid carried barrel catalog")
        for xyz in struct.iter_unpack("<3f", barrels[4:400]):
            if not all(-2 <= v <= 2 for v in xyz):
                raise ValueError("Invalid carried barrel position")
        heads = (levels / "heads.xhd").read_bytes()
        if len(heads) != 4164 or heads[:4] != b"XHD1":
            raise ValueError("Invalid detachable head catalog")
        for name, normal in struct.iter_unpack("<48sB3x", heads[4:]):
            if normal > 1 or name[-1]:
                raise ValueError("Invalid head record")
            if not name[0]:
                continue
            key = (name.rstrip(b"\0"), 0)
            if key not in entries:
                raise ValueError("Missing head prop")
            src.seek(entries[key])
            parts, joints, lit, draws = struct.unpack("<4I", src.read(16))
            if (parts, joints, lit) != (1, 1, 1) or not draws:
                raise ValueError("Expected a rigid lit head mesh")
            src.seek(entries[key]+48)
            for shader, layer, part in struct.iter_unpack("<28xBBH", src.read(draws*32)):
                if shader != 3 or layer > 1 or part:
                    raise ValueError("Invalid head draw")
            bones, = struct.unpack("<I", src.read(4))
            src.seek(bones*4+24, 1)
            if src.read(4) != bytes(4):
                raise ValueError("Expected a rigid head without a contact skin")
        moving = {"rocket1": 1, "grenade1": 1, "grenade2": 1, "brick": 1, "tnt": 1,
                  "remotemine": 1, "timedmine": 3, "proximityminebase": 2,
                  "proximitymineclip": 1, "proximityminemine": 2}
        for model, expected in moving.items():
            folder = "proximitymine" if model.startswith("proximitymine") else model
            key = (f"ob/{folder}/{model}.raw".encode("ascii"), 0)
            if key not in entries:
                raise ValueError(f"Missing moving prop {model}")
            src.seek(entries[key])
            parts, joints, lighting, draws = struct.unpack("<4I", src.read(16))
            lit = model not in ("rocket1", "grenade1", "grenade2")
            if (parts, joints, lighting) != (expected, expected, int(lit)) or not draws:
                raise ValueError(f"Invalid moving prop {model}")
            if lit:
                src.seek(entries[key]+32+16*parts)
                visible = set()
                for _ in range(draws):
                    shader, layer, part = struct.unpack("<28xBBH", src.read(32))
                    visible.add(part)
                    if shader != 3 or layer != 0:
                        raise ValueError(f"Expected an opaque lit draw in {model}")
                if visible != ({0} if parts == 1 else set(range(1, parts))):
                    raise ValueError(f"Missing or unexpected moving part in {model}")
        catalog = levels / "arcade.xar"
        arenas, = header(catalog, "<4sI", b"XAR8")
        data = catalog.read_bytes()
        if arenas != 18 or len(data) != 8+44*arenas+116*9+64*32+101+814:
            raise ValueError("Invalid arena or campaign directory")
        weapons, data = data[-814:], data[:-814]
        for name, in struct.iter_unpack("<24s", weapons[:768]):
            text, _, padding = name.partition(b"\0")
            if not text or len(text) >= 24 or any(padding) or any(c < 32 or c > 126 for c in text):
                raise ValueError("Invalid weapon name")
        if (any(n not in range(1, 32) for n in weapons[768:808])
                or weapons[808:813] != bytes([32])*5 or weapons[813] >= 27):
            raise ValueError("Invalid weapon set directory")
        bots, data = data[-101:], data[:-101]
        maps = []
        for n, modes, kind, key, difficulty, pad in struct.iter_unpack("<II32x4B", data[8:8+44*arenas]):
            if (not modes & 63 or not 1 <= n <= 28 or (n, False) in maps or pad or kind not in (1, 2, 3, 4)
                    or (kind == 2 and (key >= 9 or difficulty != 1))
                    or (kind != 2 and (key or difficulty))):
                raise ValueError("Invalid Arcade unlock rule")
            if any(not ((modes >> shift) & 15) for shift in (8, 12, 16, 20)):
                raise ValueError("Missing team starts")
            maps.append((n, False))
        # All arenas share the equipment catalog after its armour model word.
        if play[172:] != (levels / f"a{maps[0][0]}.xlv").read_bytes()[172-len(play):]:
            raise ValueError("MapMaker equipment catalog differs from Arcade")
        for n in (5, 8, 9, 12):
            waves = levels / f"a{n}.xld"
            level, sites, count, steps = header(waves, "<4s4B", b"XLD1")
            if level != n or not min(sites, count, steps) or waves.stat().st_size != 20+8*sites+12*(count+steps):
                raise ValueError(f"Invalid Last Stand waves in {waves.name}")
        for n, first, second in struct.iter_unpack("<H34x40s40s", data[8+44*arenas:-64*32]):
            for line in (first, second):
                text, _, padding = line.partition(b"\0")
                if not text or len(text) >= 40 or any(padding) or not all(32 <= c < 127 for c in text):
                    raise ValueError("Invalid mission objective")
            maps.append((n, True))
        seen = set()
        for character, kind, key, difficulty, ticks, name in struct.iter_unpack("<4BI24s", data[-64*32:]):
            text, _, padding = name.partition(b"\0")
            if (character in seen or character >= 80 or not text or len(text) >= 24 or any(padding)
                    or any(c < 32 or c > 126 for c in text) or kind not in range(1, 7)
                    or (kind == 2 and (key >= 9 or difficulty >= 3))
                    or (kind == 6 and key >= 27)
                    or (kind != 2 and (ticks or difficulty or (kind != 6 and key)))):
                raise ValueError("Invalid playable character directory")
            seen.add(character)
        previews = (levels / "preview.xpv").read_bytes()
        if len(previews) != 772 or previews[:4] != b"XPV3":
            raise ValueError("Invalid preview directory")
        with (stage / "motion.xan").open("rb") as motions:
            motions.seek(16)
            offsets = {key: pos for key, pos in struct.iter_unpack("<II56x", motions.read(64*clips))}
            definitions = roster.read_bytes()
            remaining = seen.copy()
            # Hand props use the same two-part guns as gameplay. Never
            # bake their translucent muzzle parts into the always-visible root.
            for gun in (1, 2, 7, 8, 11, 20, 22):
                key = (f"ob/chrgun{gun}/chrgun{gun}.raw".encode("ascii"), 0)
                if key not in entries:
                    raise ValueError(f"Missing preview weapon {gun}")
                src.seek(entries[key])
                parts, joints, lit, draws = struct.unpack("<4I", src.read(16))
                if (parts, joints, lit) != (2, 2, 1) or not 2 <= draws <= 64:
                    raise ValueError(f"Invalid preview weapon {gun}")
                src.seek(entries[key]+32+16*parts)
                layers = set()
                for texture, shader, layer, part in struct.iter_unpack("<I24xBBH", src.read(32*draws)):
                    if (texture >= ids and texture != 0xffffffff) or (shader, layer, part) not in ((3, 0, 0), (0, 1, 1)):
                        raise ValueError(f"Invalid preview weapon draw {gun}")
                    layers.add(layer)
                if layers != {0, 1}:
                    raise ValueError(f"Incomplete preview weapon {gun}")
            # Each stage prop uses a single rigid animation track, including
            # meshes whose visible triangles live on the second part.
            stage_props = {
                "maleperhor_prop": (630, 664), "fefutcopprop2": (694, 711),
                "femalehoodprop": (678, 671), "femalerobotprop": (680, 673, 686),
                "malecopprop": (628,), "maleresdogprop": (632,), "mrbigprop": (),
                "swampthingprop2": (660, 641), "fespacemarineprop": (712,),
            }
            for name, tracks in stage_props.items():
                key = (f"ob/props/{name}.raw".encode("ascii"), 0)
                if key not in entries:
                    raise ValueError(f"Missing stage accessory {name}")
                src.seek(entries[key])
                parts, joints, lit, draws = struct.unpack("<4I", src.read(16))
                if not 1 <= parts == joints <= 2 or lit != 1 or not 1 <= draws <= 7:
                    raise ValueError(f"Invalid stage accessory {name}")
                src.seek(entries[key]+32+16*parts)
                for texture, shader, layer, part in struct.iter_unpack("<I24xBBH", src.read(32*draws)):
                    if (texture >= ids and texture != 0xffffffff) or shader != 3 or layer or part >= parts:
                        raise ValueError(f"Invalid stage accessory draw {name}")
                for track in tracks:
                    if track not in offsets:
                        raise ValueError(f"Missing stage accessory clip {track}")
                    motions.seek(offsets[track])
                    bones, keys = struct.unpack("<II", motions.read(8))
                    if bones != 1 or keys < 2:
                        raise ValueError(f"Invalid stage accessory clip {track}")
            stage_key = (b"ob/props/frontend_stage.raw", 0)
            if stage_key not in entries:
                raise ValueError("Missing selection stage")
            src.seek(entries[stage_key])
            parts, joints, lit, draws = struct.unpack("<4I", src.read(16))
            if (parts, joints, lit, draws) != (1, 1, 1, 16):
                raise ValueError("Invalid selection stage")
            src.seek(16+16*parts, 1)
            for shader, layer in struct.iter_unpack("<28xBB2x", src.read(32*draws)):
                if shader != 3 or layer:
                    raise ValueError("Invalid selection stage draw")
            with (stage / "effects.xsb").open("rb") as fx:
                fx.seek(16)
                cues = list(struct.iter_unpack("<III20x", fx.read(32*1215)))
            voices = (levels / "voices.xvc").read_bytes()
            if len(voices) != 3844 or voices[:4] != b"XVC1":
                raise ValueError("Invalid damage voice table")
            for cue, in struct.iter_unpack("<H", voices[4:]):
                if cue and (cue >= len(cues) or not 0 < cues[cue][1] <= 43568 or cues[cue][2] != 0xffffffff):
                    raise ValueError("Invalid damage voice sample")
            bank_size = (stage / "effects.xsb").stat().st_size
            for cue in (*range(47, 81), *range(83, 87), 222):
                offset, samples, loop = cues[cue]
                if (not 0 < samples <= 91448 or loop != 0xffffffff or
                        offset < 16+32*len(cues) or offset+2*samples > bank_size):
                    raise ValueError(f"Invalid result sound {cue}")
            for cue in (145, 188, 207, 208, 209, 210, 213, 214, 217, 655, 816):
                _, samples, loop = cues[cue]
                if not samples or loop != 0xffffffff:
                    raise ValueError("Missing reward, impact, arrival or guard sound")
            for cue in (139, 178, 186):
                _, samples, loop = cues[cue]
                if not samples or loop != 0xffffffff:
                    raise ValueError("Missing TNT sound")
            for character, *sequence, voice, loops in struct.iter_unpack("<6H", previews[4:]):
                if loops > 7 or not all(sequence[:2]) or (not sequence[2] and loops & 4):
                    raise ValueError("Invalid preview playback")
                if not sequence[2]:
                    sequence.pop()
                if voice:
                    if voice >= len(cues):
                        raise ValueError("Missing preview voice")
                    _, samples, loop = cues[voice]
                    if not 0 < samples <= 327680 or loop != 0xffffffff:
                        raise ValueError("Invalid preview voice")
                if character not in remaining:
                    raise ValueError("Unknown or duplicate preview character")
                remaining.remove(character)
                model, female, scale = struct.unpack_from("<48sIf", definitions, 8+56*character)
                model_key = (model.rstrip(b"\0"), 0)
                if model_key not in entries:
                    raise ValueError("Missing preview model")
                src.seek(entries[model_key])
                parts, joints, _, draws = struct.unpack("<4I", src.read(16))
                if not 18 <= joints <= 32 or not draws or female > 1 or not 0 < scale <= 3:
                    raise ValueError("Invalid preview model")
                src.seek(16+16*parts, 1)
                for shader, layer in struct.iter_unpack("<28xBB2x", src.read(32*draws)):
                    if shader != 5 or layer > 1:
                        raise ValueError("Invalid preview draw")
                for key in sequence:
                    if key not in offsets:
                        raise ValueError("Missing preview motion")
                    motions.seek(offsets[key])
                    bones, keys = struct.unpack("<II", motions.read(8))
                    if not 18 <= bones <= 24 or keys < 2:
                        raise ValueError("Invalid preview motion")
        for i, (kind, key, *members) in enumerate(struct.iter_unpack("<12B", bots[:96])):
            if ((kind != 1 or key) if not i else
                    (kind not in (2, 6) or key >= (9 if kind == 2 else 27))):
                raise ValueError("Invalid bot set requirement")
            if not set(members).issubset(seen):
                raise ValueError("Unknown preset bot")
        if max(bots[96:]) >= 27:
            raise ValueError("Unknown bonus bot challenge")
        guns = (levels / "guns.xgs").read_bytes()
        if len(guns) != 4+29*152 or guns[:4] != b"XGS2":
            raise ValueError("Invalid gun site catalog")
        for damaged in (b"ob/autogun/autogundam.raw", b"ob/autogun/autodeerdam.raw"):
            if (damaged, 0) not in entries:
                raise ValueError("Missing damaged gun mesh")
            src.seek(entries[damaged, 0])
            if struct.unpack("<3I", src.read(12)) != (2, 2, 0):
                raise ValueError("Invalid damaged gun mesh")
        expected_sites = {(9, 0): 1, (12, 0): 1, (13, 0): 1, (24, 0): 3,
                          (5, 1): 3, (8, 1): 5, (14, 1): 3, (21, 1): 1, (24, 1): 2, (27, 1): 9}
        gun_meshes = {420: (b"ob/autogun/autogun.raw", 3), 423: (b"ob/autogun/autodeer.raw", 3),
                      425: (b"ob/fixedgun/fixedgun.raw", 10)}
        for level, story, modes, model, flags, weapon, *pose, asset in struct.iter_unpack("<HH4I21f48s", guns[4:]):
            key = (level, story)
            if (not expected_sites.get(key) or model not in gun_meshes or not modes or
                    modes & ~(448 if story else 63) or flags != (32 if model == 425 else 2) or
                    not 0 < weapon <= 32 or not all(math.isfinite(v) for v in pose)):
                raise ValueError("Invalid gun placement")
            if model != 425 and not (pose[7] > 0 and pose[8] <= pose[10] <= pose[9] and pose[11] > 0):
                raise ValueError("Invalid automatic gun sweep")
            if pose[12:15] == pose[15:18] or (pose[15:18] == pose[18:21]) != (model != 425):
                raise ValueError("Invalid gun pivot or muzzle")
            expected_sites[key] -= 1
            name, parts = gun_meshes[model]
            if asset.rstrip(b"\0") != name or (name, 0) not in entries:
                raise ValueError("Missing gun mesh")
            src.seek(entries[name, 0])
            if struct.unpack("<3I", src.read(12)) != (parts, parts, 0):
                raise ValueError("Invalid gun mesh")
        for filename, signature, table_count, total, limit in (
                ("glows.xlg", b"XLG1", 28, 681, 128), ("tileglow.xlg", b"XTG1", 105, 217, 28)):
            glows = (levels / filename).read_bytes()
            magic, *counts = struct.unpack_from(f"<4s{table_count}H", glows)
            start = 4+2*table_count
            if (magic != signature or max(counts) > limit or sum(counts) != total or
                    len(glows) != start+80*total):
                raise ValueError("Invalid room glow table")
            for room, kind, directional, *data in struct.iter_unpack("<HBB18f4B", glows[start:]):
                if (not room or kind not in (0, 2) or directional > 1 or max(data[-4:]) > 127 or
                        not all(map(math.isfinite, data[:18]))):
                    raise ValueError("Invalid room glow source")
        vents = (levels / "vents.xfx").read_bytes()
        if len(vents) != 68 or vents[:4] != b"XFX1":
            raise ValueError("Invalid smoke vent catalog")
        sites = list(struct.iter_unpack("<HH3f", vents[4:]))
        if ([(level, story) for level, story, *_ in sites] != [(14, 0)]*2+[(14, 1)]*2 or
                any(not math.isfinite(v) for _, _, *xyz in sites for v in xyz) or
                [r[2:] for r in sites[:2]] != [r[2:] for r in sites[2:]] or sites[0] == sites[1]):
            raise ValueError("Invalid smoke vent placements")
        stand = (levels / "stand.xbf").read_bytes()
        if len(stand) != 260 or stand[:4] != b"XBF1":
            raise ValueError("Invalid Last Stand catalog")
        for record, in struct.iter_unpack("<128s", stand[4:]):
            value, end, padding = record.partition(b"\0")
            lines = value.split(b"\n")
            if (not end or any(padding) or len(lines) > 3 or
                    any(not line or len(line) > 63 or any(c < 32 or c > 126 for c in line)
                        for line in lines)):
                raise ValueError("Invalid Last Stand briefing")
        scenarios = (levels / "challenges.xch").read_bytes()
        if len(scenarios) != 12+27*488 or struct.unpack_from("<4sII", scenarios) != (b"XCH2", 27, 488):
            raise ValueError("Invalid challenge catalog")
        for i in range(27):
            brief = scenarios[52+488*i:308+488*i].partition(b"\0")
            lines = brief[0].splitlines()
            if (not brief[1] or not 1 <= len(lines) <= 5 or
                    any(not row or len(row) > 63 or any(c < 32 or c > 126 for c in row)
                        for row in lines) or any(c != 10 and c < 32 for c in brief[0])):
                raise ValueError("Invalid Challenge briefing")
            rank, counter = struct.unpack_from("<BB", scenarios, 12+488*i+314)
            if rank > 1 or counter > 4:
                raise ValueError("Invalid Challenge HUD rule")
            if scenarios[12+488*i+316] not in seen:
                raise ValueError("Missing challenge preview character")
            entry = (scenarios[12+488*i+296], False)
            if entry not in maps:
                maps.append(entry)
        checked_models = set()
        checked_levels = set()
        for number, story in maps:
            path = levels / f"{'s' if story else 'a'}{number}.xlv"
            n, mode, _, tune = header(path, "<4s4I", b"XLVN")
            if n != number or mode != story or (tune and not (music / f"{1000+tune}.xmu").is_file()):
                raise ValueError(f"Invalid level or music reference in {path.name}")
            with path.open("rb") as level_file:
                level_file.seek(-33*236-80-33*40-4*48, 2)
                for _ in range(4):
                    key = (level_file.read(48).rstrip(b"\0"), 0)
                    if key not in entries:
                        raise ValueError(f"Missing cartridge model for {path.name}")
                    src.seek(entries[key])
                    parts, joints, _, draws = struct.unpack("<4I", src.read(16))
                    if parts != 1 or joints != 1 or not draws:
                        raise ValueError(f"Invalid cartridge mesh for {path.name}")
                for row in struct.iter_unpack("<9f2H", level_file.read(33*40)):
                    if (not all(-2 <= c <= 2 for c in row[:6]) or
                            not all(0 <= j <= 1 for j in row[6:9]) or max(row[9:]) > 4):
                        raise ValueError(f"Invalid cartridge rule for {path.name}")
                shell, *points, vy, vz = struct.unpack("<48s8f", level_file.read(80))
                shell_key = (shell.rstrip(b"\0"), 0)
                if (shell_key not in entries or points[:3] == points[3:] or
                        not all(-2 <= c <= 2 for c in points) or not -1 < vy < 0 < vz < 1):
                    raise ValueError(f"Invalid shotgun cartridge in {path.name}")
                src.seek(entries[shell_key])
                parts, joints, _, draws = struct.unpack("<4I", src.read(16))
                if parts != 1 or joints != 1 or not draws:
                    raise ValueError(f"Invalid shotgun cartridge mesh in {path.name}")
                views = level_file.read()
            if len(views) != 33*236 or views != play[-33*236:]:
                raise ValueError(f"Inconsistent weapon data for {path.name}")
            for choice, row in enumerate(struct.iter_unpack("<48s12x48siff48s10f4B6f", views)):
                name, carried, part, travel, decay, pivots, *rates, flash, wait, stages, guard, x, y, z, ox, oy, oz = row
                if not choice:
                    continue
                key = (name.rstrip(b"\0"), 0)
                if key not in entries or not all(-360 <= r <= 360 for r in rates):
                    raise ValueError(f"Invalid view model for choice {choice}")
                if wait > 60 or stages > 2 or guard > 60 or not all(-2 <= c <= 2 for c in (x, y, z, ox, oy, oz)):
                    raise ValueError(f"Invalid shot timing or pivot for choice {choice}")
                src.seek(entries[key])
                parts, _, _, draws = struct.unpack("<4I", src.read(16))
                if flash >= parts:
                    raise ValueError(f"Missing flash part for choice {choice}")
                src.seek(entries[key]+32+16*parts)
                layers = list(struct.iter_unpack("<29xBH", src.read(32*draws)))
                if (any(layer and (not flash or index != flash) for layer, index in layers) or
                        (flash and sum(index == flash for _, index in layers) != 1)):
                    raise ValueError(f"Unexpected flash layout for choice {choice}")
                if choice == 21:
                    tip, base, _ = struct.iter_unpack("<I3f", pivots)
                    if tip[0] or base[0] or tip == base or not all(
                            -2 <= c <= 2 for c in tip[1:]+base[1:]):
                        raise ValueError("Invalid TNT fuse path")
                for piece, x, y, z in struct.iter_unpack("<I3f", pivots):
                    if not piece:
                        continue
                    src.seek(entries[key])
                    parts, = struct.unpack("<I", src.read(4))
                    if piece >= min(16, parts) or not all(-2 <= c <= 2 for c in (x, y, z)):
                        raise ValueError(f"Invalid pivot for choice {choice}")
                    src.seek(entries[key]+32+16*piece)
                    joint, parent, draws = struct.unpack("<xbb11xH", src.read(16))
                    if joint != piece or parent != 0 or not draws:
                        raise ValueError(f"Invalid rotating part for choice {choice}")
                if part != -1:
                    if key not in entries or not 0 < part < 16 or not -1 <= travel < 0 or not 0 <= decay <= 1:
                        raise ValueError(f"Invalid weapon motion for choice {choice}")
                    src.seek(entries[key])
                    parts, _, _, total = struct.unpack("<4I", src.read(16))
                    if part >= parts:
                        raise ValueError(f"Missing moving part for choice {choice}")
                    src.seek(entries[key]+32+16*part)
                    joint, parent, child, first, draws = struct.unpack("<xbbb8xHH", src.read(16))
                    if ((joint, parent, child) != (part, 0, -1) or not draws or first+draws > total):
                        raise ValueError(f"Unexpected weapon hierarchy for choice {choice}")
                    src.seek(entries[key]+32+16*parts+32*first)
                    packet = src.read(32*draws)
                    if len(packet) != 32*draws or any(layer or index != part for layer, index in
                                                       struct.iter_unpack("<29xBH", packet)):
                        raise ValueError(f"Invalid moving weapon geometry for choice {choice}")
                for asset in (name, carried):
                    key = (asset.rstrip(b"\0"), 0)
                    if key not in entries:
                        raise ValueError(f"Missing equipment mesh {choice} in {path.name}")
                    if key in checked_models:
                        continue
                    src.seek(entries[key])
                    parts, joints, _, draws = struct.unpack("<4I", src.read(16))
                    if not parts or not 1 <= joints <= 16 or not draws:
                        raise ValueError(f"Invalid equipment mesh {key}")
                    checked_models.add(key)
            if story:
                for suffix, magic, length in ((".xen", b"XEN1", 28), (".xrw", b"XRW1", 20)):
                    sidecar = path.with_suffix(suffix)
                    level, rows = header(sidecar, "<4sHH", magic)
                    if level != n or sidecar.stat().st_size != 8+rows*length:
                        raise ValueError(f"Invalid story table {sidecar.name}")
            asset = f"bg/level{n}/level{n}.raw".encode("ascii")
            for room, magic in ((0, b"XRG3"), (0xffffffff, b"XCL2")):
                if (asset, room) not in entries:
                    raise ValueError(f"Missing geometry for {path.name}")
                src.seek(entries[asset, room])
                if src.read(4) != magic:
                    raise ValueError(f"Incompatible geometry for {path.name}")
            if asset not in checked_levels:
                src.seek(entries[asset, 0]+4)
                rooms, links, portals, points, lights = struct.unpack("<5I", src.read(20))
                rows = [n for _, n in struct.iter_unpack("<iI", src.read(24))]
                size = (48 + 32*rooms + 4*links + 52*portals + 12*points + 28*lights
                        + 4*((lights+31)//32)*sum(rows))
                if (not 0 < rooms <= 4096 or lights > 300 or len(rows) != 3 or
                        any(bool(n) != bool(lights) for n in rows) or
                        size != graph_sizes[asset, 0] or size > 1024*1024):
                    raise ValueError(f"Invalid room or lighting index for {path.name}")
                panes = 0
                for room in range(1, rooms+1):
                    if (asset, room) not in entries:
                        raise ValueError(f"Missing room {room} for {path.name}")
                    src.seek(entries[asset, room])
                    parts, joints, lighting, draws = struct.unpack("<4I", src.read(16))
                    if not 0 < parts <= 65535 or joints or lighting or draws > 65535:
                        raise ValueError(f"Invalid static room {room} for {path.name}")
                    vertex_start, = struct.unpack("<I", src.read(4))
                    src.seek(entries[asset, room]+32)
                    hierarchy = list(struct.iter_unpack("<12xHH", src.read(16*parts)))
                    data = src.read(32*draws)
                    if len(data) != 32*draws or any(shader != 1 for shader in data[28::32]):
                        raise ValueError(f"Invalid room shader in {path.name} room {room}")
                    # Room meshes have no rig or skeletal shape records.
                    rig, shapes, nodes, faces = struct.unpack("<I24xIII", src.read(40))
                    boxes = level_size = parts-1
                    while level_size > 8:
                        level_size = (level_size+7)//8
                        boxes += level_size
                    end = src.tell()-entries[asset, room]+24*nodes+4*faces+24*boxes
                    if rig or shapes or end>vertex_start or len(hierarchy)!=parts:
                        raise ValueError(f"Invalid room bounds in {path.name} room {room}")
                    covered = 0
                    for section, (first, length) in enumerate(hierarchy):
                        if first != covered or first+length > draws:
                            raise ValueError(f"Invalid section in {path.name} room {room}")
                        covered += length
                        opaque = section < parts-1
                        indices = 0
                        for pos in range(first*32, covered*32, 32):
                            size, layer, part = struct.unpack_from("<HxBH", data, pos+26)
                            if part != section or layer != int(not opaque) or not size or size % 3:
                                raise ValueError(f"Invalid section draw in {path.name} room {room}")
                            indices += size
                        if opaque and not 0 < indices <= 128*3:
                            raise ValueError(f"Invalid opaque section in {path.name} room {room}")
                    if covered != draws:
                        raise ValueError(f"Unassigned room draws in {path.name} room {room}")
                    groups = 0
                    for group, verts, indices, layer, part in struct.iter_unpack("<12xI8xHHxBH", data):
                        if group >> 24 > 34:
                            raise ValueError("Invalid room impact family")
                        group &= 0xffffff
                        if not group:
                            continue
                        groups += 1
                        if (group != groups or not 0 < verts <= 128 or verts % 4 or
                                indices != 6*(verts//4) or layer != 1 or part != parts-1):
                            raise ValueError(f"Invalid glass group in {path.name} room {room}")
                        panes += verts//4
                if n in (13, 21) and not panes:
                    raise ValueError(f"Missing challenge glass in {path.name}")
                checked_levels.add(asset)
    print(f"Checked {arenas} arenas, 9 missions and {clips} motion entries", flush=True)


def check_player(xbe):
    executable = xbe.read_bytes()
    if not all(path in executable for path in (b"D:\\geometry.xms", b"D:\\textures.xtn",
                                                b"D:\\effects.xsb", b"D:\\music\\", b"D:\\motion.xan",
                                                b"D:\\levels\\hud.xhf", b"D:\\levels\\arcade.xar", b"D:\\levels\\maps.xmm", b"D:\\levels\\mapitems.xmi", b"D:\\levels\\maproutes.xmr", b"D:\\levels\\mapplay.xmp",
                                                b"D:\\roster.xrc", b"D:\\levels\\preview.xpv",
                                                b"D:\\levels\\front.xfe", b"D:\\levels\\credits.xcr",
                                                b"D:\\levels\\cheats.xct", b"D:\\levels\\heads.xhd", b"D:\\levels\\barrels.xbr", b"D:\\levels\\demo%u.xdm", b"D:\\levels\\voices.xvc", b"D:\\levels\\stand.xbf", b"D:\\levels\\vents.xfx", b"D:\\levels\\glows.xlg", b"D:\\levels\\tileglow.xlg", b"D:\\levels\\guns.xgs", b"TSX-NATIVE-323-MANUAL")):
        raise ValueError("The executable lacks support for the native Xbox asset set")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?", default=GAME / "disc/TimeSplitters.iso")
    args = parser.parse_args()
    if sys.version_info < (3, 11):
        raise ValueError("Use Python 3.11 or later")
    if any(importlib.util.find_spec(name) is None for name in ("numpy", "PIL")):
        raise ValueError("The installer needs NumPy and Pillow in the active Python environment")
    if not BUILD.resolve().is_relative_to(ROOT):
        raise ValueError("Build directory outside repository")
    xbe = BUILD / "native/default.xbe"
    if not xbe.is_file():
        raise ValueError("Build the Xbox title with bash src/xbox/build.sh first")
    check_player(xbe)
    if not args.image.is_file():
        raise FileNotFoundError(args.image)
    destination = BUILD / "install/TimeSplitters-X"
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
        check_install(stage)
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
