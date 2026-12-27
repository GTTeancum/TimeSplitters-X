"""Resolve fixed-level setup and navigation records from the verified USA disc."""
from pathlib import Path
import struct
import math
import sys


class Image:
    def __init__(self, path):
        self.data = path.read_bytes()
        start, = struct.unpack_from("<I", self.data, 28)
        width, n = struct.unpack_from("<HH", self.data, 42)
        self.segments = [struct.unpack_from("<5I", self.data, start+i*width) for i in range(n)]

    def offset(self, address):
        for kind, start, base, _, size in self.segments:
            if kind == 1 and base <= address < base+size:
                return start+address-base
        raise ValueError("Level record outside disc image")

    def read(self, fmt, address):
        return struct.unpack_from("<"+fmt, self.data, self.offset(address))

    def model(self, number):
        kind, _, _, name, _, _, flags = self.read("7I", 0x3590c0+28*number)
        pos = self.offset(name)
        key = self.data[pos:self.data.index(b"\0", pos)].removeprefix(b"host0:")
        if not key.startswith(b"ob/") or len(key)>47:
            raise ValueError("Bad prop model")
        return kind, flags, key

    def setup(self, level, story, words=24):
        # Extract the addresses selected by the two authored level tables.
        first, table, sentinel = ((2, 0x3a12d0, 0x227b84) if story else
                                  (1, 0x3a1120, 0x227ae8))
        if level < first:
            return None
        entry, = self.read("I", table+4*(level-first))
        if entry == sentinel:
            return None
        upper, a, b = self.read("3I", entry)
        lower = a if a >> 16 == 0x2445 else b
        if upper >> 16 != 0x3c02 or lower >> 16 != 0x2445:
            raise ValueError("Unknown level setup address")
        ptr = (upper & 65535)*65536 + ((lower & 65535) ^ 32768) - 32768
        return self.read(f"{words}I", ptr)


def navigation(data):
    version, n, edges = struct.unpack_from("<3I", data)
    if version != 1 or len(data)!=12+28*n+20*edges or n>65535 or edges>65535:
        raise ValueError("Bad navigation table")
    ids, nodes, links = {}, [], []
    for i in range(n):
        ref, flags, group, x, y, z, yaw = struct.unpack_from("<IIh2x4f", data, 12+28*i)
        if ref in ids:
            raise ValueError("Ambiguous waypoint")
        ids[ref] = i
        nodes.append((ref, flags, group, x, y, z, yaw))
        links.append([])
    exits = {}
    for link, (flags, a, b, _, _) in enumerate(struct.iter_unpack("<5I", data[12+28*n:])):
        left, right = ids[a], ids[b]
        if flags > 65535:
            raise ValueError("Unsupported navigation flags")
        def connect(src, dst):
            arc = (src, dst, link, flags)
            links[src].append(arc)
            if nodes[src][2] != nodes[dst][2]:
                exits.setdefault(nodes[src][2], []).append(arc)
        connect(left, right)
        if not flags & 2:
            connect(right, left)
    pads, arcs = bytearray(), bytearray()
    ranges = {}
    for group, doors in exits.items():
        ranges[group] = len(arcs)//8, len(doors)
        for arc in doors:
            arcs.extend(struct.pack("<4H", *arc))
    for row, adjacent in zip(nodes, links):
        ref, flags, group, *pose = row
        pads.extend(struct.pack("<IIhH4fIIH2x", ref, flags, group, len(adjacent),
                                *pose, len(arcs)//8, *ranges.get(group, (0, 0))))
        for arc in adjacent:
            arcs.extend(struct.pack("<4H", *arc))
    return ids, pads, arcs


def weapon_pivots(archive):
    # First-person object roots carry the attachment points in model space.
    pivots = {}
    with archive.open("rb") as f:
        magic, offset, size = struct.unpack("<4sII", f.read(12))
        if magic != b"P4CK" or size % 60:
            raise ValueError("Invalid object archive")
        f.seek(offset)
        for raw, start, length, flags in struct.iter_unpack("<48sIII", f.read(size)):
            name = raw.partition(b"\0")[0]
            if not name.startswith((b"ob/gun", b"ob/chrgun", b"ob/autogun/", b"ob/fixedgun/")):
                continue
            if flags:
                raise ValueError("Compressed weapon model")
            f.seek(start)
            data = f.read(length)
            obj, = struct.unpack_from("<I", data, 4)
            parts, = struct.unpack_from("<I", data, obj)
            base = obj - 80*parts
            if base < 0 or not parts:
                raise ValueError("Invalid weapon root")
            table, = struct.unpack_from("<I", data, base+72)
            pivots[name] = [struct.unpack_from("<3f", data, table+12*i)
                            for i in range(data[base+7])]
    return pivots


def carried_origins(image, target):
    # Shared carried barrel positions and chrPropTick stance flags.
    flags = bytearray(33)
    with (target / "barrels.xbr").open("xb") as out:
        out.write(b"XBR2")
        for choice in range(33):
            right, = image.read("h", 0x3690f8+8*choice+4)
            point = (0., 0., 0.)
            if right >= 0:
                base = 0x366218+400*right
                model, = image.read("I", base+4)
                flags[choice] = image.read("I", base+28)[0] & 6
                points = image.pivots[image.model(model)[2]]
                if points or any(2 <= image.read("I", base+off)[0] <= 7 for off in (52, 188)):
                    if len(points) != 1 or not all(-2 <= v <= 2 for v in points[0]):
                        raise ValueError("Invalid carried barrel marker")
                    point = points[0]
            out.write(struct.pack("<3f", *point))
        out.write(flags)


def pickup_catalog(image, number):
    # Resolve the authored equipment sets and both item variants on the host.
    era = image.read("I", 0x3a1560+4*(number-2))[0] if 2 <= number <= 27 else 0x227ed0
    armour = {0x227ea0: 354, 0x227eb8: 356, 0x227ed0: 358}[era]
    catalog = bytearray(struct.pack("<I", armour))
    for i in range(18):
        catalog.extend(struct.pack("<5B", *image.read("5I", 0x3340f8+20*i)))
    catalog.extend(bytes(2))
    for i in range(33):
        left, right = image.read("hh", 0x3690f8+8*i+2)
        if right < 0:
            catalog.extend(bytes(20))
            continue
        model, box, group, amount = image.read("III4xI", 0x366218+400*right+8)
        single = amount
        if left >= 0 and image.read("I", 0x366218+400*left+16)[0] == group:
            amount *= 2
        catalog.extend(struct.pack("<5I", model, box, group, amount, single))
    for i in range(320, 385):
        catalog.extend(struct.pack("<48s", image.model(i)[2]))
    for i in range(15):
        catalog.extend(struct.pack("<I", *image.read("I", 0x3661a0+8*i)))
    order = image.read("33I", 0x369200)
    if sorted(order) != list(range(33)):
        raise ValueError("Invalid weapon cycle")
    catalog.extend(struct.pack("<33I", *order))
    for i in range(33):
        rank, left, right = image.read("3h", 0x3690f8+8*i)
        catalog.extend(struct.pack("<Hh", rank, right))
        if right < 0:
            catalog.extend(struct.pack("<4x2f128x", 60, 60))
            continue
        base = 0x366218+400*right
        pose_flags = image.read("I", base+28)[0] & 2
        group, capacity = image.read("Ii", base+16)
        catalog.extend(struct.pack("<BBh", group, 2 if left >= 0 else 1, capacity))
        zoom, minimum = image.read("2f", base+44)
        if not 0 < minimum <= zoom <= 60:
            raise ValueError("Invalid weapon sight range")
        catalog.extend(struct.pack("<2f", zoom, minimum))
        for offset in (52, 188):
            kind, _, press, repeat, ricochet, power, effect, speed, scatter, cost, _, cue = (
                image.read("IiII5f2Ii", base+offset))
            alternate_cue, = image.read("I", base+offset+48)
            if not 0 < alternate_cue <= 255:
                raise ValueError("Invalid Gun Sounds cue")
            catalog.extend(struct.pack("<4H4fHBB", kind, press, repeat, cost,
                                       power, speed, scatter, ricochet, cue, pose_flags, alternate_cue))
            # Each fire mode owns a distinct camera-space impulse and decay.
            recoil = image.read("ff4xf", base+offset+56) + image.read("4f", base+offset+88)
            recoil += image.read("2f", base+offset+128)  # right motor impulse and decay
            if not all(0 <= value <= 1 for value in recoil):
                raise ValueError("Invalid weapon motion coefficients")
            catalog.extend(struct.pack("<9f", *recoil))
    # fireCartridges uses two model markers for origin and direction.
    # Store the scaled vector so a shot needs no asset traversal.
    cases = image.read("4I", 0x3a8e10)
    for model in cases:
        catalog.extend(struct.pack("<48s", image.model(model)[2]))
    for i in range(33):
        right, = image.read("h", 0x3690f8+8*i+4)
        base = 0x366218+400*right
        first, last = image.read("2i", base+0x158) if right >= 0 else (-1, -1)
        if first < 0 and right != 23:
            catalog.extend(bytes(40))
            continue
        points = image.pivots[image.model(image.read("I", base)[0])[2]]
        # The revolver has no port markers. fireCartridges uses its zero
        # vector and gunUpdate releases the spent rounds during reload.
        if right == 23:
            points = [(0., 0., 0.)]
            first = last = 0
        if not (0 <= first < len(points) and 0 <= last < len(points)):
            raise ValueError("Invalid cartridge markers")
        spread = image.read("3f", base+0x144)
        scale, = image.read("f", base+0x150)
        velocity = [(b-a)*scale for a, b in zip(points[first], points[last])]
        ids = [image.read("i", base+off+4)[0] for off in (52, 188)]
        catalog.extend(struct.pack("<9f2H", *points[first], *velocity, *spread,
                                   *(0 if k == -1 else 1+cases.index(k) for k in ids)))
    # gunReload creates two model 222 shells. updateShotgunReload seats
    # them at markers 0 and 1 on the same barrel that uses hinge marker 3.
    shotgun = image.model(image.read("I", 0x366218+400*24)[0])[2]
    seats = image.pivots[shotgun]
    velocity_y, velocity_z = image.read("2f", 0x3b47f0-0x73f0)
    catalog.extend(struct.pack("<48s8f", image.model(222)[2], *seats[0], *seats[1],
                               velocity_y, velocity_z))
    # Store camera-space placement with the Xbox model key. The two hands
    # share a mesh and reflect the lateral displacement about the view axis.
    for i in range(33):
        left, right = image.read("hh", 0x3690f8+8*i+2)
        if right < 0:
            catalog.extend(bytes(236))
            continue
        if left >= 0 and left != right:
            raise ValueError("Mismatched paired view models")
        base = 0x366218+400*right
        model, carried = image.read("II", base)
        # gunUpdateParts translates this part along the weapon's local Z.
        # Both triggers use identical travel on the supplied models.
        part, = image.read("i", base+0x170)
        travel, decay = image.read("ff", base+52+72) if part >= 0 else (0., 0.)
        if part >= 0 and (not 0 < part < 16 or not -1 <= travel < 0 or
                          not 0 <= decay <= 1 or (travel, decay) != image.read("ff", base+188+72)):
            raise ValueError("Unsupported weapon part motion")
        catalog.extend(struct.pack("<48s3f48siff", image.model(model)[2], *image.read("3f", base+32),
                                   image.model(carried)[2], part, travel, decay))
        # Spindle, first lever and second lever. gunUpdateParts and
        # updateShotgunReload also address three pivots directly.
        points = image.pivots[image.model(model)[2]]
        markers = list(image.read("3i", base+0x160))
        parts = list(image.read("3i", base+0x174))
        if right == 5:
            markers[1:], parts[1:] = [1, 2], [5, 4]
        if right == 24:
            markers[1], parts[1] = 3, 2
        # TNT has no articulated pieces. Its first two root markers
        # describe the burning fuse from tip to base (updateFuse).
        if right == 18 and (markers != [-1]*3 or len(points) != 2 or
                            points[0] == points[1] or
                            not all(-2 <= c <= 2 for p in points for c in p)):
            raise ValueError("Invalid TNT fuse markers")
        for index, (marker, piece) in enumerate(zip(markers, parts)):
            if marker < 0:
                if right == 18 and index < 2:
                    catalog.extend(struct.pack("<I3f", 0, *points[index]))
                else:
                    catalog.extend(bytes(16))
                continue
            if not 0 <= marker < len(points) or not 0 < piece < 16:
                raise ValueError("Invalid weapon rotation")
            catalog.extend(struct.pack("<I3f", piece, *points[marker]))
        for mode in (52, 188):
            catalog.extend(struct.pack("<2f", *image.read("2f", base+mode+80)))
        levers = image.read("6f", base+52+104)
        if levers != image.read("6f", base+188+104):
            raise ValueError("Inconsistent weapon lever timing")
        catalog.extend(struct.pack("<6f", *levers))
        marker, = image.read("i", base+0x16c)
        flash, wait, stages, guard = image.read("4i", base+0x180)
        if ((marker < 0) != (flash < 0) or marker >= len(points) or
                flash not in (-1, 1, 2) or not 0 <= stages <= 2 or
                not 0 <= wait <= 60 or not 0 <= guard <= 60):
            raise ValueError("Invalid gun timing or muzzle marker")
        # The fixed flash on gun5 has no random rotation marker.
        pivot = points[marker] if marker >= 0 else (0., 0., 0.)
        piece = 2 if right == 4 else max(0, flash)
        # playerFireShots uses a separate origin from the rotating flash.
        # A negative marker means the hand's local origin.
        port, = image.read("i", base+0x154)
        if not -1 <= port < len(points):
            raise ValueError("Invalid shot origin marker")
        origin = points[port] if port >= 0 else (0., 0., 0.)
        if not all(-2 <= value <= 2 for value in origin):
            raise ValueError("Invalid local shot origin")
        catalog.extend(struct.pack("<4B6f", piece, wait, stages, guard, *pivot, *origin))
    return catalog


def lamp_records(data):
    """partGfx uses the center, four corners and their midpoints for visibility."""
    _, root, portals = struct.unpack_from("<3I", data)
    rows = bytearray()
    for room, pos in enumerate(range(root+44, portals-3, 44), 1):
        obj, = struct.unpack_from("<I", data, pos)
        if not obj:
            break
        parts, = struct.unpack_from("<I", data, obj)
        if parts > obj//80:
            raise ValueError("Invalid room part count")
        for part in range(obj-80*parts, obj, 80):
            count, offset = struct.unpack_from("<b9xI", data, part+6)
            for i in range(count):
                at = offset+i*152
                kind, texture, directional = struct.unpack_from("<Ihh", data, at)
                if kind not in (0, 2):
                    continue
                points = struct.unpack_from("<18f", data, at+68)
                blue, green, red = struct.unpack_from("<3B", data, at+141)
                if texture or not all(map(math.isfinite, points)) or max(red, green, blue)>127:
                    raise ValueError("Unsupported room glow")
                rows.extend(struct.pack("<HBB18f4B", room, kind, bool(directional),
                                        *points, red, green, blue, 0))
    return rows


def tile_glows(archive, target):
    lamps = [bytes() for _ in range(105)]
    with archive.open("rb") as f:
        magic, table, size = struct.unpack("<4sII", f.read(12))
        if magic != b"P4CK" or size % 60:
            raise ValueError("Invalid tile archive")
        f.seek(table)
        for raw, start, length, flags in struct.iter_unpack("<48sIII", f.read(size)):
            name = raw.partition(b"\0")[0].decode("ascii")
            if not name.startswith("ob/tile") or not length:
                continue
            theme, tile = map(int, name.split("/")[1][4:].split("_"))
            if flags or not 1 <= theme <= 5 or not 1 <= tile <= 21:
                raise ValueError("Invalid tile light source")
            f.seek(start)
            lamps[21*(theme-1)+tile-1] = lamp_records(f.read(length))
    with (target / "tileglow.xlg").open("xb") as out:
        out.write(struct.pack("<4s105H", b"XTG1", *(len(row)//80 for row in lamps)))
        out.writelines(lamps)


def volumes(archive, target):
    lamps = [bytes() for _ in range(28)]
    result = {}
    with archive.open("rb") as f:
        magic, table, size = struct.unpack("<4sII", f.read(12))
        if magic != b"P4CK" or size % 60:
            raise ValueError("Invalid background archive")
        f.seek(table)
        for raw, start, length, flags in struct.iter_unpack("<48sIII", f.read(size)):
            name = raw.partition(b"\0")[0].decode("ascii")
            if not name.startswith("bg/level") or not length:
                continue
            if flags or length < 16:
                raise ValueError("Invalid level volume header")
            number = int(name.split("/")[1][5:])
            if not 1 <= number <= len(lamps):
                raise ValueError("Invalid background number")
            f.seek(start)
            lamps[number-1] = lamp_records(f.read(length))
            f.seek(start+12)
            offset, = struct.unpack("<I", f.read(4))
            if not offset:
                continue
            if offset+4 > length:
                raise ValueError("Invalid volume offset")
            f.seek(start+offset)
            count, = struct.unpack("<I", f.read(4))
            if offset+4+44*count > length:
                raise ValueError("Invalid volume count")
            result[name] = {row[0]: row[1:] for row in
                            struct.iter_unpack("<II9f", f.read(44*count))}
    with (target / "glows.xlg").open("xb") as out:
        out.write(struct.pack("<4s28H", b"XLG1", *(len(row)//80 for row in lamps)))
        out.writelines(lamps)
    return result


def story_cast(image, number, setup, ids, path):
    # Resolve local character slots and preset indices once during installation.
    tables = {2: 0x333dc4, 5: 0x333e48, 8: 0x333df0, 9: 0x333ecc,
              14: 0x333ea0, 21: 0x333e1c, 23: 0x333d98, 24: 0x333e74, 27: 0x333ef8}
    people = image.read("11I", tables[number])
    choices = image.read("5I", 0x3340f8+20*setup[1])
    # Order matches StoryPost::Role. Bit 18 selects immediate activation.
    roles = (8, 0x10000, 0x4000, 0x8000, 0x80000, 0x100000, 0x200000,
             0x400000, 0x1000000, 0x2000000)
    with path.open("xb") as out:
        out.write(struct.pack("<4sHH", b"XEN1", number, setup[11]))
        for index in range(setup[11]):
            start, trigger, mask, state, item, option = image.read("4IiI", setup[10]+24*index)
            role = roles.index(state & ~0x40000)
            route = []
            if role == 1:
                if option >= setup[13]:
                    raise ValueError("Unknown enemy patrol")
                address, size = image.read("II", setup[12]+8*option)
                if size % 4 or not 8 <= size <= 36:
                    raise ValueError("Invalid patrol size")
                refs = image.read(f"{size//4}i", address)
                if refs[-1] != -1:
                    raise ValueError("Missing patrol terminator")
                route = [ids[ref] for ref in refs[:-1]]
                option = 0
            if start not in ids or not -1 <= item < 5 or mask & ~0x1cf:
                raise ValueError("Invalid story placement")
            out.write(struct.pack("<HH8B8H", start, ids[trigger] if trigger else 65535,
                                  people[mask & 15], choices[item] if item >= 0 else 0,
                                  (mask >> 6) & 7, role, option, bool(state & 0x40000),
                                  len(route), index, *(route+[0]*(8-len(route)))))
    waves = []
    for index in range(setup[17]):
        row = image.read("6i4HfI", setup[16]+52*index)
        mask, person, item, state, trigger, spawn, active, options, total, watch, delay, flags = row
        # An unused Mansion record contains a placement rather than a wave.
        if not active or not total or not (mask & 448):
            continue
        # Zero is a timed wave without a waypoint or carried-item gate.
        if not 0 <= person < len(people) or not -1 <= item < 5 or flags & ~6:
            raise ValueError("Invalid reinforcement")
        near = far = 0
        if spawn < 0:
            if spawn >> 16 != -4096:
                raise ValueError("Unknown relative spawn")
            near, far = spawn & 255, (spawn >> 8) & 255
            start = 65535
        else:
            start = ids[spawn]
        waves.append(struct.pack("<3H10Bf", ids[trigger] if flags & 2 else 65535, start,
                                 ids[watch] if watch else 65535, people[person],
                                 choices[item] if item >= 0 else 0, (mask >> 6) & 7,
                                 roles.index(state & ~0x40000), options, active, total,
                                 near, far, flags | bool(state & 0x40000), delay))
    with path.with_suffix(".xrw").open("xb") as out:
        out.write(struct.pack("<4sHH", b"XRW1", number, len(waves)))
        out.writelines(waves)


# Wave table, wave count, character table and item preset by arena.
LAST_STAND = {5: (0x381120, 6, 0x333e48, 4), 8: (0x381640, 5, 0x333df0, 2),
              9: (0x380b28, 7, 0x333ecc, 7), 12: (0x381a88, 6, 0x333ef8, 7)}


def last_stand(image, number, setup, ids, path):
    base, count, roster, preset = LAST_STAND[number]
    people = image.read("11I", roster)
    alternate = image.read("11I", 0x3340c8) if number == 9 else people
    choices = image.read("5I", 0x3340f8+20*preset)
    sites = bytearray()
    groups = set()
    for i in range(setup[11]):
        ref, _, person, state, item, group = image.read("6i", setup[10]+24*i)
        if not 0 <= person < 11 or not -1 <= item < 5 or state not in (8, 0x100000):
            raise ValueError("Invalid Last Stand placement")
        groups.add(group)
        sites.extend(struct.pack("<H6B", ids[ref], group, people[person], alternate[person],
                                 choices[item] if item >= 0 else 0, state == 0x100000, 0))
    extra, low, high = image.read("iff", base+216*count)
    if extra != -1 and extra not in groups:
        raise ValueError("Unknown Last Stand reinforcement group")
    steps, waves = bytearray(), bytearray()
    for i in range(count):
        pos = base+216*i
        delay, repeat = image.read("fI", pos)
        batches, reference = image.read("If", pos+208)
        if not 1 <= batches <= 10 or not repeat:
            raise ValueError("Invalid Last Stand wave")
        waves.extend(struct.pack("<ffHBB", delay, reference, len(steps)//12, batches, repeat))
        for j in range(batches):
            amount, group, target, spacing, pause = image.read("3I2f", pos+8+20*j)
            if group not in groups or not amount:
                raise ValueError("Invalid Last Stand wave group")
            steps.extend(struct.pack("<4Bff", amount, group, target, 0, spacing, pause))
    with path.open("xb") as out:
        out.write(struct.pack("<4s4Biff", b"XLD1", number, setup[11], count, len(steps)//12,
                              extra, low, high))
        out.write(sites+waves+steps)


def vehicle_paths(image, number, story, setup):
    # The two taxis are explicitly story-only even though the arcade
    # setup contains their records. Compile relative paths into world
    # coordinates and signed circular arcs, with one link for each lap.
    routes, spans = bytearray(), bytearray()
    if number == 27 and not story:
        return routes, spans
    for i in range(setup[19]):
        mask, model, relative, base, count, *options = image.read("8I", setup[18]+32*i)
        if model not in (311, 312) or relative != 1 or any(options) or not 3 <= count <= 64:
            raise ValueError("Unsupported vehicle path")
        first = len(spans)//76
        reset = False
        indices = {}
        for j in range(count):
            op, x, y, z, angle, radius, axis, speed, pitch, roll, offset = image.read(
                "I10f", base+44*j)
            if j == count-1:
                if op not in (5, 7):
                    raise ValueError("Unterminated vehicle route")
                # The helicopter resumes the first arc at its current
                # speed. Taxis also repeat the initial placement.
                loop = indices[0 if op == 5 else int(offset)]
                repeat_placement = op == 5
                break
            indices[j] = len(spans)//76
            if op == 6:
                origin = (x, y, z)
                heading = angle
                # Placement initializes the two tilt channels in the
                # opposite order from subsequent steering targets.
                initial = (speed, roll, pitch, offset)
                reset = True
                continue
            if not j or op not in (0, 1, 2, 4):
                raise ValueError("Invalid vehicle segment")
            turn = signed_radius = 0.
            delta = (x, y, z)
            if op in (1, 2):
                if axis != 90 or radius <= 0:
                    raise ValueError("Invalid vehicle arc")
                sign = 1 if op == 1 else -1
                turn = math.radians(sign*((sign*(angle-heading)) % 360))
                signed_radius = sign*radius
                a = math.radians(heading)
                delta = (signed_radius*(math.cos(a)-math.cos(a+turn)), 0.,
                         signed_radius*(math.sin(a+turn)-math.sin(a)))
                length = radius*abs(turn)
            elif op == 4:
                length = speed
            else:
                length = math.hypot(*delta)
            if not length > 0:
                raise ValueError("Empty vehicle segment")
            spans.extend(struct.pack("<18fI", *origin, *delta, math.radians(heading), turn,
                                     signed_radius, length, speed, pitch, roll, offset,
                                     *initial, int(reset) | (2 if op == 4 else 0)))
            reset = False
            origin = tuple(a+b for a, b in zip(origin, delta))
            if turn:
                heading = angle
        routes.extend(struct.pack("<6I48s", mask, model, first, len(spans)//76, loop,
                                  repeat_placement,
                                  image.model(model)[2]))
    return routes, spans


def level_file(image, number, story, setup, data, path, boxes):
    title, code, tune, sky, glow, color = image.read("IIIiII", 0x333920+24*(number-1))
    if code != number:
        raise ValueError("Unexpected level metadata")
    ids, pads, arcs = navigation(data)
    if story:
        story_cast(image, number, setup, ids, path.with_suffix(".xen"))
    elif number in LAST_STAND:
        last_stand(image, number, setup, ids, path.with_suffix(".xld"))
    starts, props, pickups = bytearray(), bytearray(), bytearray()
    for i in range(setup[9]):
        modes, ref, roles = image.read("3I", setup[8]+16*i)
        starts.extend(struct.pack("<III", modes, ids[ref], roles))
    for field in (2, 22):
        for i in range(setup[field+1]):
            modes, model, x, y, z, yaw, extra = image.read("II4fi", setup[field]+28*i)
            kind, flags, name = image.model(model)
            props.extend(struct.pack("<4I4fi48s", modes, model, kind, flags, x, y, z, yaw, extra, name))
            props.extend(bytes(24))
    if number == 5 and not story:
        # Barrel Blast adds a separate list after ordinary setup. Keep the
        # repeated placement at pad 1139 as two independent props. The game
        # locates floor-relative waypoints before applying the Y offset.
        refs = image.read("73i", 0x33b470)
        if refs[-1] != -1 or any(ref not in ids for ref in refs[:-1]):
            raise ValueError("Invalid Barrel Blast placement list")
        kind, flags, name = image.model(202)
        for ref in refs[:-1]:
            props.extend(struct.pack("<4I4fi48s24x", 0x80000000, 202, kind, flags,
                                     0., .01, 0., 0., ids[ref], name))
    # Local-space travel for the sliding and lifting leaves. Some closed
    # scenery uses a door model with no travel in the original setup.
    travel = {169: (-1.5, 0), 170: (0.7, 0), 171: (0, 1.9), 172: (0, 1.9),
              173: (-1.5, 0), 192: (2, 0), 193: (-2.75, 0), 280: (1.1, 0), 282: (0, 3)}
    for i in range(setup[7]):
        modes, model, volume, door = image.read("4I", setup[6]+16*i)
        room, x, y, z, w, h, depth, pitch, yaw, roll = boxes[volume]
        if pitch or roll or not door or model == 170:
            raise ValueError("Unsupported door geometry")
        dx, dy = travel.get(model, (0, 2.75 if model in (174,175,179,180,181,182,183) else 0))
        kind, flags, name = image.model(model)
        props.extend(struct.pack("<4I4fi48sI5f", modes, model, kind, flags, x, y, z,
                                 math.degrees(yaw), door, name, room, w, h, depth, dx, dy))
    for i in range(setup[5]):
        row = list(image.read("Ii9I", setup[4]+48*i))
        row[6] = ids[row[6]]
        pickups.extend(struct.pack("<Ii9I", *row))
    escort = bytearray()
    if not story and setup[13]:
        address, length = image.read("II", setup[12])
        if setup[13] != 1 or not 8 <= length <= 262144 or length % 4:
            raise ValueError("Unexpected escort route size")
        route = image.read(f"{length//4}i", address)
        if route[-1] != -1:
            raise ValueError("Unterminated escort route")
        for ref in route[:-1]:
            escort.extend(struct.pack("<I", ids[ref]))
    zone = (0., 0., 0., 0.)
    for i in range(5):
        level, x, z, radius, grace = image.read("I4f", 0x32c440+20*i)
        if level == number and not story:
            zone = x, z, radius, grace
    sky_asset = image.model(sky)[2] if sky >= 0 else b""
    clear = 0xff000000 | (color >> 8)
    routes, spans = vehicle_paths(image, number, story, setup)
    header = struct.pack("<4s5I9I4f48sII", b"XLVN", number, int(story), title, tune, clear,
                         glow, setup[0], setup[1], len(ids), len(arcs)//8,
                         len(starts)//12, len(props)//108, len(pickups)//44, len(escort)//4,
                         *zone, sky_asset, len(routes)//72, len(spans)//76)
    with path.open("xb") as out:
        out.write(header+pads+arcs+starts+props+pickups+escort+routes+spans+pickup_catalog(image, number))


def hud_fonts(image, path):
    with path.open("xb") as out:
        out.write(b"XHF2")
        for index in range(5):
            atlas, metrics, pairs = image.read("3I", 0x3198a8+24*index)
            for glyph in range(96):
                x, y, right, bottom, top = image.read("4Hb", atlas+10*glyph)
                left, trailing, advance = image.read("3i", metrics+12*glyph)
                out.write(struct.pack("<4B4b", x, y, right-x, bottom-y,
                                      top, left, trailing, advance))
            out.write(struct.pack("<121b", *image.read("121i", pairs)))


def last_stand_briefings(image, target):
    # drawLastStand uses the zombie objective on level 8 and bases elsewhere.
    with (target / "stand.xbf").open("xb") as out:
        out.write(b"XBF1")
        for index in (1131, 1132):
            start = image.offset(image.read("I", 0x313750+4*index)[0])
            value = image.data[start:image.data.index(b"\0", start)]
            lines = value.split(b"\n")
            if (len(value) >= 128 or len(lines) > 3 or
                    any(not line or len(line) > 63 or any(c < 32 or c > 126 for c in line)
                        for line in lines)):
                raise ValueError("Invalid Last Stand objective")
            out.write(struct.pack("<128s", value))


def challenges(image, target):
    # Resolve table references and specialized objectives on the host.
    objectives = {0x21de28: 8, 0x21df90: 9, 0x25a398: 10, 0x2756b0: 11}

    def text(index, size):
        pointer, = image.read("I", 0x313750+4*index)
        start = image.offset(pointer)
        value = image.data[start:image.data.index(b"\0", start)]
        if not 0 < len(value) < size or any(c != 10 and not 32 <= c <= 126 for c in value):
            raise ValueError("Invalid challenge text")
        return value

    with (target / "challenges.xch").open("xb") as out:
        out.write(struct.pack("<4sII", b"XCH2", 27, 488))
        for i in range(27):
            row = image.read("16i", 0x32dae0+64*i)
            title, level, mode, flags, conditions, count, preset = row[:7]
            cast, start, choice, description = row[12:]
            items = row[7:12] if preset < 0 else image.read("5I", 0x3340f8+20*preset)
            if not 1 <= count <= 5 or not (target / f"a{level}.xlv").is_file():
                raise ValueError("Missing challenge level or conditions")
            members = bytearray()
            for j in range(11):
                character, incoming, outgoing, team = image.read("iffi", cast+16*j)
                if character < 0:
                    break
                members.extend(struct.pack("<BB2xff", character, team, incoming, outgoing))
            checks = bytearray()
            for j in range(count):
                role, units, metric, subject, compare, goal = image.read("HH4i", conditions+20*j)
                if metric == 8:
                    metric, subject = objectives[subject], 0
                if metric == 7 and subject != 23:
                    raise ValueError("Unknown challenge statistic")
                checks.extend(struct.pack("<4Bi", role | (units << 4), metric, subject, compare, goal))
            # Resolve gameModeDisplayRank and challengeGetDisplayScore at install time.
            rank_case, = image.read("I", 0x3a07a0+4*i)
            ranks = {0x21cc88: False, 0x21cc90: True, 0x21cc98: len(members) > 12}
            counter_case = image.read("I", 0x3a0940+4*i)[0] if i < 18 else 0x21f524
            counters = {0x21f524: 0, 0x21f3d0: 1, 0x21f478: 2, 0x21f4ac: 3, 0x21f4e0: 4}
            if rank_case not in ranks or counter_case not in counters:
                raise ValueError("Unknown Challenge HUD rule")
            out.write(struct.pack("<40s256s4BIi8B", text(title, 40), text(description, 256),
                                  level, mode, len(members)//12, count, flags | 32, start,
                                  *items, choice, ranks[rank_case], counters[counter_case]))
            out.write(members.ljust(132, b"\0"))
            out.write(checks.ljust(40, b"\0"))


def credits(image, target):
    # creditsTextTick centres the sum of the vertical spacers on each page.
    pages, lines, pending = [], [], []
    y = 0
    for i in range(183):
        size, color, alpha, kind, key, reserved, delay, hold = image.read("3IiHHff", 0x36d850+28*i)
        if kind == -1:
            break
        if kind == 0:
            y += size
        elif kind == 4:
            if not 0 <= y <= 224 or delay or not 0 <= hold <= 5:
                raise ValueError("Invalid credit page")
            pages.append(struct.pack("<BBH", len(lines), len(pending), round(60*(8+hold))))
            for row, align, font, tint, text in pending:
                lines.append(struct.pack("<4B32s", 112-y//2+row, align, font, tint, text))
            pending.clear()
            y = 0
        else:
            if (kind not in (1, 2, 3) or size not in (2, 4) or alpha != 128
                    or color not in (0x40648080, 0x80808080) or reserved):
                raise ValueError("Invalid credit style")
            pointer, = image.read("I", 0x313750+4*key)
            pos = image.offset(pointer)
            text = image.data[pos:image.data.index(b"\0", pos)]
            if not 0 < len(text) < 32 or any(c < 32 or c > 126 for c in text):
                raise ValueError("Invalid credit text")
            pending.append((y, kind-1, size, int(color == 0x40648080), text))
    if kind != -1 or pending or len(pages) != 15 or len(lines) != 106:
        raise ValueError("Incomplete credits")
    with (target / "credits.xcr").open("xb") as out:
        scene, tune = image.read("II", 0x333920+24*35+4)
        if scene != 105 or not 1 <= tune <= 27:
            raise ValueError("Invalid credits tune")
        out.write(struct.pack("<4sI", b"XCR1", 1000+tune))
        out.writelines(pages)
        out.writelines(lines)


def arcade_directory(image, arenas):
    # Convert levelAvail and levelAvailSTORY into regular solo campaign gates.
    order = image.read("19I", 0x354aa0)
    story = [image.read("H", 0x32c33a+8*i)[0] for i in range(9)]
    if order[-1] != 100 or len(arenas) != 18 or set(order[:-1]) != set(arenas):
        raise ValueError("Unexpected standard Arcade map list")
    for number in order[:-1]:
        branch, = image.read("I", 0x3a0ba0+4*(number-2))
        kind, key, difficulty = 1, 0, 0
        if branch == 0x224e04:
            gate, = image.read("I", 0x3a0b30+4*(number-2))
            if gate in (0x224d94, 0x224da8):
                address = 0x333728 if gate == 0x224d94 else 0x333738
                kind, *args = image.read("4I", address)
                if kind not in (3, 4) or any(args):
                    raise ValueError("Unexpected Arcade chapter requirement")
            elif gate != 0x224dbc:
                raise ValueError("Unknown Arcade story requirement")
        elif branch in range(0x224e38, 0x224ef9, 24):
            address = 0x333748+16*((branch-0x224e20)//24)
            kind, target, compare, ticks = image.read("4I", address)
            difficulty = target & 0xffff
            if (kind, difficulty, compare, ticks) != (2, 1, 2, 0):
                raise ValueError("Unexpected Arcade mission requirement")
            key = story.index(target >> 16)
        elif branch != 0x224e18:
            raise ValueError("Unknown Arcade unlock rule")
        yield arenas[number]+bytes((kind, key, difficulty, 0))


def attract_clips(archive, files, target):
    # demoLoad and replayTick use a 112-byte setup and 26-byte input records.
    # Expand variable spans here so a native catch-up tick costs one sample.
    for index in range(1, 8):
        offset, size, flags = files[f"game/demos/demo{index:02}.raw"]
        if flags or size != 112 + 3600*26:
            raise ValueError("Invalid title recording size")
        archive.seek(offset)
        header = archive.read(112)
        players, views, bots = struct.unpack_from("<3I", header)
        level, _, mode, difficulty, rules = struct.unpack_from("<5I", header, 64)
        # playerRestart reads byte 0x15 for the solo player. The five
        # following bytes are the recorded opponents, in roster order.
        actor, cast = header[21], header[22:27]
        if (players != 1 or views != 1 or not 1 <= level <= 28 or
                (mode, bots, difficulty, rules) not in ((7, 0, 0, 0), (3, 5, 1, 2)) or
                max(cast) >= 80 or actor >= 80):
            raise ValueError("Unsupported title recording setup")
        samples = bytearray()
        previous = 0
        # replayReset seeds the generator with 1. The recording stores
        # its low word and cumulative draw count before each input span.
        state, draws = 2, 0
        for span, advance, tick, old, held, press, release, lx, rx, ly, ry, low, count in struct.iter_unpack(
                "<BBI4H4BII", archive.read(size-112)):
            if (not 1 <= span <= 5 or span != advance or tick*12 != len(samples) or
                    previous != old or press != held & ~old or release != old & ~held or held & ~0x204b):
                raise ValueError("Inconsistent title recording input")
            # Original default bindings to native LT, RT, Black, A and D-pad Right.
            buttons = ((held & 3) << 6) | ((held & 8) << 2) | ((held & 64) >> 6) | ((held & 8192) << 2)
            if not draws <= count <= draws+1024:
                raise ValueError("Invalid title recording draw count")
            while draws < count:
                rotated = ((state >> 1) | ((state & 1) << 32)) ^ ((state << 12) & 0xffffffff)
                state = rotated ^ ((rotated >> 20) & 4095)
                draws += 1
            if (state & 0xffffffff) != low:
                raise ValueError("Invalid title recording random state")
            # Zero marks continuation ticks. Store the carry bit as 1 or 2
            # so even a checkpoint with a zero low word is unambiguous.
            samples.extend(struct.pack("<H4BHI", buttons, ly, ry, lx, rx, 1+(state >> 32), low))
            samples.extend(struct.pack("<H4BHI", buttons, ly, ry, lx, rx, 0, 0)*(span-1))
            previous = held
        if not 3600 <= len(samples)//12 <= 3800:
            raise ValueError("Unexpected title recording duration")
        with (target / f"demo{index}.xdm").open("xb") as out:
            out.write(struct.pack("<4sI4B5s", b"XDM2", len(samples)//12, level, mode,
                                  bots, actor, cast))
            out.write(samples)


def map_routes(image, archive, files, target):
    """Index authored local routes and keep the exit masks used by mmMakeSeals."""
    doors = bytearray()
    exits = []
    for tile in range(21):
        base = 0x357940+116*tile
        n, = image.read("I", base+28)
        if not 1 <= n <= 8:
            raise ValueError("Invalid number of tile openings")
        plugs, = image.read(f"{5*n}s", base+32)
        doors.extend(struct.pack("<I40s", n, plugs))
        offset, = image.read("I", 0x3578e8+4*tile)
        masks = {}
        while True:
            ref, mask = image.read("hH", offset)
            if ref <= 0:
                break
            if mask >= 1 << n or not mask or ref in masks:
                raise ValueError("Invalid tile doorway mask")
            masks[ref] = mask
            offset += 4
        exits.append(masks)

    records, directory, cache = bytearray(), bytearray(), {}
    for theme in range(5):
        for tile in range(21):
            key = f"pad/data/tile{theme+1}_{tile+1}.raw"
            if key not in files:
                key = f"pad/data/tile1_{tile+1}.raw"
            if key in cache:
                directory.extend(cache[key])
                continue
            pos, length, flags = files[key]
            archive.seek(pos)
            raw = archive.read(length)
            version, count, links = struct.unpack_from("<3I", raw)
            end = 12+28*count
            # This disc entry ends on the 143rd complete link. Do not
            # consume archive alignment bytes as a 144th route.
            if key == "pad/data/tile1_17.raw" and (count, links, length) == (76, 144, 5000):
                links = 143
            if flags or version != 1 or len(raw) != end+20*links:
                raise ValueError(f"Invalid route data {key}")
            row = struct.pack("<IHH", len(records), count, links)
            cache[key] = row
            directory.extend(row)
            ids = {}
            for ref, bits, group, x, y, z, yaw in struct.iter_unpack("<IIh2x4f", raw[12:end]):
                if ref in ids or not 0 <= group < 256 or not all(map(math.isfinite, (x, y, z, yaw))):
                    raise ValueError(f"Invalid tile waypoint {key}")
                ids[ref] = len(ids)
                records.extend(struct.pack("<HBBH2x4f", ref, bits, group,
                                           exits[tile].get(ref, 0), x, y, z, yaw))
            if not exits[tile].keys() <= ids.keys():
                raise ValueError(f"Unresolved doorway {key}")
            for bits, a, b, _, _ in struct.iter_unpack("<5I", raw[end:]):
                records.extend(struct.pack("<3H", ids[a], ids[b], bits))
    (target / "maproutes.xmr").write_bytes(b"XMR1"+doors+directory+records)


def mapmaker(image, archive, files, target):
    """Convert mmLoadTiles, mmMakeTileRotations and the ten revision 114 maps."""
    def string(address):
        pos = image.offset(address)
        return image.data[pos:image.data.index(b"\0", pos)]

    def label(index):
        text = string(image.read("I", 0x313750+4*index)[0])
        if not 0 < len(text) < 24 or not all(32 <= c <= 126 for c in text):
            raise ValueError("Invalid MapMaker label")
        return text

    with (target / "mapitems.xmi").open("wb") as out:
        out.write(struct.pack("<4s10I", b"XMI1", *image.read("10I", 0x3582f8)))
        for i in range(20):
            text, group, color, model = image.read("3Ii", 0x358320+16*i)
            out.write(struct.pack("<24sIIi", label(text), group, color, model))
        for i in range(5):
            out.write(struct.pack("<24s", label(image.read("I", 0x3566cc+8*i)[0])))
        for i, tune in enumerate(image.read("24B", 0x3566f8)):
            out.write(struct.pack("<I24s", tune, label(image.read("I", 0x356714+8*i)[0])))
        for theme in range(5):
            for tile in range(21):
                key = f"pad/data/tile{theme+1}_{tile+1}.raw"
                if key not in files:
                    key = f"pad/data/tile1_{tile+1}.raw"
                pos, length, flags = files[key]
                archive.seek(pos)
                raw = archive.read(length)
                version, count, _ = struct.unpack_from("<3I", raw)
                # tile1_17 declares one more navigation link than it stores.
                # Only the complete waypoint array is needed for the editor.
                if flags or version != 1 or len(raw) < 12+28*count:
                    raise ValueError(f"Invalid tile waypoint data {key}")
                # mm_makepadinfo exposes only flag 16 points for item placement.
                points = [(ref, x, y, z, yaw) for ref, bits, _, x, y, z, yaw in
                          struct.iter_unpack("<3I4f", raw[12:12+28*count]) if bits & 16]
                if not 0 < len(points) <= 64 or len(set(p[0] for p in points)) != len(points):
                    raise ValueError(f"Invalid item points {key}")
                out.write(struct.pack("<I", len(points)))
                for p in points:
                    out.write(struct.pack("<I4f", *p))

    with (target / "maps.xmm").open("wb") as out:
        out.write(struct.pack("<4sII", b"XMM2", 21, 10))
        out.write(struct.pack("<21H", *(image.read("I", 0x357940+116*i+24)[0]
                                        for i in range(21))))
        for tile in range(21):
            w, d, h, pointer = image.read("4I", 0x357940+116*tile)
            if not (1 <= w <= 9 and 1 <= d <= 9 and 1 <= h <= 3):
                raise ValueError("Invalid MapMaker dimensions")
            cells, = image.read(f"{w*d*h}s", pointer)
            for rotation in range(4):
                out.write(struct.pack("<3B243s", w, d, h, cells))
                # Rotate each floor clockwise along with its four exit bits.
                cells = bytes((v & 240) | ((v << 1) & 15) | ((v >> 3) & 1)
                              for floor in range(h) for x in range(w)
                              for z in reversed(range(d))
                              for v in [cells[floor*w*d+z*w+x]])
                w, d = d, w
        for index in range(10):
            title, path = image.read("II", 0x3572d8+index*8)
            name = string(image.read("I", 0x313750+4*title)[0])
            key = string(path).removeprefix(b"host0:").decode("ascii")
            pos, length, flags = files[key]
            if flags or not 204 <= length <= 8188 or not 0 < len(name) < 32:
                raise ValueError(f"Invalid MapMaker entry {key}")
            archive.seek(pos)
            raw = archive.read(length)
            if (struct.unpack_from("<4I", raw) != (0x1324626, 114, 0x1324627, 172) or
                    struct.unpack_from("<2I", raw, 188) != (0x1324628, length-204) or
                    struct.unpack_from("<2I", raw, length-8) != (0x1324629, length-8)):
                raise ValueError(f"Invalid MapMaker chunks in {key}")
            modes, count, theme, tune = struct.unpack_from("<IIHH", raw, 16)
            description = raw[60:188].partition(b"\0")[0]
            tiles, items = [], []
            cursor = 196
            for _ in range(count):
                tile, n, light, pulse, phase, x, y, z, rotation = struct.unpack_from(
                    "<I6xHI2B2x4i", raw, cursor)
                cursor += 36
                if tile >= 21 or not 0 <= rotation < 4 or cursor+4*n > length-8:
                    raise ValueError(f"Invalid tile in {key}")
                tiles.append(struct.pack("<3b5BHHI", x, y, z, tile, rotation, pulse, phase,
                                         0, len(items), n, ((light >> 1) & 0x7f7f7f00) | 128))
                for _ in range(n):
                    items.append(raw[cursor:cursor+4])
                    cursor += 4
            if cursor != length-8 or not 0 < count <= 220 or len(items) > 2048:
                raise ValueError(f"Invalid MapMaker counts in {key}")
            out.write(struct.pack("<32s128sI4H", name, description, modes, theme, tune,
                                  count, len(items)))
            out.writelines(tiles)
            out.writelines(items)


def selection_previews(image, roster, target):
    # selectChar and animTick index this table by character, not menu position.
    with (target / "preview.xpv").open("xb") as preview:
        if image.model(497)[2] != b"ob/props/frontend_stage.raw":
            raise ValueError("Unexpected character selection stage")
        preview.write(b"XPV3")
        for character in roster:
            idle, action, end = image.read("3I", 0x352fe0+20*character)
            if end == 0xffffffff:
                end = 0
            if not min(idle, action) or max(idle, action, end) > 65535:
                raise ValueError("Invalid character selection animation")
            profile, = image.read("I", 0x3650e4+44*character)
            voice, = image.read("h", profile+0x30)
            if not 0 <= voice < 1215:
                raise ValueError("Invalid character selection voice")
            # animReset and animMake override the file flags. Idle and
            # exit normally loop, while the confirmation plays once.
            loops = int(idle not in (476, 524, 525))
            if action in (553, 554):
                loops |= 2
            if end and end != 692:
                loops |= 4
            preview.write(struct.pack("<6H", character, idle, action, end, voice, loops))


def damage_voices(image, target):
    # propDamage uses two zero-terminated lists, independent of the
    # selection voice at +0x30. Preserve repeated IDs and their weights.
    with (target / "voices.xvc").open("xb") as out:
        out.write(b"XVC1")
        for character in range(80):
            profile, = image.read("I", 0x3650e4+44*character)
            for offset, capacity in ((0, 18), (36, 6)):
                ids = image.read(f"{capacity}H", profile+offset)
                n = ids.index(0) if 0 in ids else capacity
                if any(cue >= 1215 for cue in ids[:n]):
                    raise ValueError("Invalid damage voice")
                out.write(struct.pack(f"<{capacity}H", *(ids[:n]+(0,)*(capacity-n))))


def gun_sites(image, target):
    # lvLevelSetup selects 64-byte gun records independently of normal props.
    records = []
    for number in range(1, 29):
        for story in (False, True):
            setup = image.setup(number, story)
            if not setup:
                continue
            if setup[21] > 9:
                raise ValueError("Unexpected gun site count")
            for index in range(setup[21]):
                modes, model, flags, weapon, *pose = image.read("4I12f", setup[20]+64*index)
                kind, _, name = image.model(model)
                if (kind != 512 or model not in (420, 423, 425) or
                        flags != (32 if model == 425 else 2) or
                        not modes or modes & ~(448 if story else 63) or
                        not 0 < weapon <= 32 or not all(math.isfinite(x) for x in pose)):
                    raise ValueError("Invalid gun site")
                points = image.pivots[name]
                if len(points) != (3 if model == 425 else 2):
                    raise ValueError("Missing gun pivot or muzzle")
                pivot, *muzzles = points if model == 425 else reversed(points)
                sockets = (*pivot, *muzzles[0], *muzzles[-1])
                if not all(math.isfinite(v) for v in sockets):
                    raise ValueError("Invalid gun socket")
                records.append(struct.pack("<HH4I21f48s", number, story, modes, model,
                                           flags, weapon, *pose, *sockets, name))
    if len(records) != 29:
        raise ValueError("Incomplete gun site catalog")
    (target / "guns.xgs").write_bytes(b"XGS2"+b"".join(records))


def smoke_vents(image, target):
    # lvLevelSetup walks 20-byte effect records after the remote props.
    rows = []
    for number in range(1, 29):
        for story in (False, True):
            setup = image.setup(number, story, 26)
            if not setup:
                continue
            if setup[25] > 2:
                raise ValueError("Unexpected level effect count")
            for i in range(setup[25]):
                kind, x, y, z, option = image.read("I3fI", setup[24]+20*i)
                if kind or option or not all(math.isfinite(v) for v in (x, y, z)):
                    raise ValueError("Unsupported level effect")
                rows.append(struct.pack("<HH3f", number, story, x, y, z))
    if len(rows) != 4:
        raise ValueError("Incomplete smoke vent catalog")
    (target / "vents.xfx").write_bytes(b"XFX1"+b"".join(rows))


def check_particle_assets(image):
    # particleStreamGfx 0x2a0338 adds the texture index to 0x369810.
    # The preceding record is a label, not the first texture.
    groups = (
        ((0, 1, 2, 4, 5, 6, 7, 8, 15), "smoke01b", 128, 64),
        ((9, 10, 11), "glow_004b", 128, 64),
        ((3, 12, 16), "star", 64, 64),
        ((18, 20), "explo_02b", 128, 64),
        ((19,), "star2", 32, 32),
        ((21,), "glow_128", 128, 128),
    )
    for styles, name, width, height in groups:
        for style in styles:
            index, = image.read("I", 0x3698c0 + 104 * style)
            pointer, w, h = image.read("3I", 0x369810 + 16 * index)
            path = image.read("48s", pointer)[0].split(b"\0", 1)[0]
            if (path, w, h) != (f"host0:textures/misc/{name}.qpm".encode(), width, height):
                raise ValueError(f"Unexpected particle texture for group {style}")


def build(source, target):
    image = Image(source / "SLUS_200.90")
    check_particle_assets(image)
    image.pivots = weapon_pivots(source / "PAK/OB.PAK")
    target.mkdir()
    tile_glows(source / "PAK/OB.PAK", target)
    smoke_vents(image, target)
    gun_sites(image, target)
    carried_origins(image, target)
    hud_fonts(image, target / "hud.xhf")
    damage_voices(image, target)
    # The front-end scene has its own music entry and twenty overlapping
    # logo tracks. Keep the user's animation data in the converted set.
    scene, tune = image.read("II", 0x333920+24*32+4)
    if scene != 102 or not 1 <= tune <= 27:
        raise ValueError("Invalid front-end music")
    with (target / "front.xfe").open("xb") as out:
        out.write(struct.pack("<4sI", b"XFE3", 1000+tune))
        for i in range(20):
            row = image.read("I14f", 0x3525c8+60*i)
            if (row[0] not in (1, 2) or not 0 <= row[1] < row[2] <= 6
                    or any(not 0 <= x <= 4 for x in row[3:])):
                raise ValueError("Invalid logo layer")
            out.write(struct.pack("<I14f", *row))
        # loadingGfx uses the localized notice with its original blank line.
        pointer, = image.read("I", 0x313750+4*854)
        pos = image.offset(pointer)
        notice = image.data[pos:image.data.index(b"\0", pos)].splitlines()
        if len(notice) != 5 or any(len(line) >= 128 or
                                   any(c < 32 or c > 126 for c in line) for line in notice):
            raise ValueError("Invalid loading notice")
        for line in notice:
            out.write(struct.pack("<128s", line))
        # frontfxReset loads five images. frontfxGfx selects them in draw
        # order from parallel arrays with space for six elements each.
        if image.read("I", 0x352a90) != (5,):
            raise ValueError("Unexpected title flare count")
        for i in range(5):
            slot, = image.read("I", 0x352ac4+4*i)
            if slot >= 5:
                raise ValueError("Invalid title flare index")
            ptr, = image.read("I", 0x352a78+4*slot)
            name = image.read("48s", ptr)[0].partition(b"\0")[0].removeprefix(b"host0:")
            if name not in {f"textures/misc/flare{k}.qpm".encode() for k in (1,4,5,6,7)}:
                raise ValueError("Invalid title flare texture")
            scale, = image.read("f", 0x352a94+4*i)
            radius, = image.read("f", 0x352aac+4*i)
            rgb = image.read("3f", 0x352adc+12*i)
            if not -2 <= scale <= 2 or not 0 < radius <= 1 or not all(0 <= v <= 1 for v in rgb):
                raise ValueError("Invalid title flare parameters")
            tint = sum(round(127*v) << shift for v, shift in zip(rgb, (16, 8, 0)))
            out.write(struct.pack("<48sffI", name, scale, radius*256, tint))
    # cheatsUpdate resolves a single solo time or Challenge win per entry.
    missions = [image.read("H", 0x32c33a+8*i)[0] for i in range(9)]
    with (target / "cheats.xct").open("xb") as out:
        out.write(b"XCT1")
        for i in range(15):
            title, modes, rules = image.read("3I", 0x333868+12*i)
            count, kind, target_id, compare, ticks = image.read("5I", rules)
            if count != 1 or modes not in (1, 3):
                raise ValueError("Unexpected cheat availability")
            if kind == 2 and compare == 0 and ticks and target_id & 65535 < 3:
                key, difficulty = missions.index(target_id >> 16), target_id & 65535
            elif kind == 6 and compare == 2 and target_id < 27 and not ticks:
                key, difficulty = target_id, 0
            else:
                raise ValueError("Unknown cheat gate")
            pos = image.offset(image.read("I", 0x313750+4*title)[0])
            name = image.data[pos:image.data.index(b"\0", pos)]
            if not 0 < len(name) < 32 or any(c < 32 or c > 126 for c in name):
                raise ValueError("Invalid cheat name")
            out.write(struct.pack("<4BI32s", modes, kind, key, difficulty, ticks, name))
    # chrGetChrHeadPropUse maps appearances to rigid prop meshes. The
    # default permission is a separate test on the original character.
    normal = image.read("25I", 0x3a89b0)
    with (target / "heads.xhd").open("xb") as out:
        out.write(b"XHD1")
        branches = image.read("73I", 0x3a8880)
        for i in range(80):
            branch = branches[i] if i < len(branches) else 0x288694
            key = b""
            if branch != 0x288694:
                if branch not in range(0x288488, 0x288691, 8):
                    raise ValueError("Unknown head model selection")
                model, = image.read("H", branch if branch == 0x288690 else branch+4)
                key = image.model(model)[2]
                if not key.startswith(b"ob/chrs/") or not key.endswith(b"_head.raw"):
                    raise ValueError("Invalid head mesh")
            detachable = 40 <= i <= 64 and normal[i-40] == 0x2886f0
            out.write(struct.pack("<48sB3x", key, detachable))
    credits(image, target)
    arenas = {}
    missions = set()
    boxes = volumes(source / "PAK/BG.PAK", target)
    with (source / "PAK/MISC.PAK").open("rb") as f:
        magic, table, size = struct.unpack("<4sII", f.read(12))
        if magic != b"P4CK" or size%60:
            raise ValueError("Invalid waypoint archive")
        f.seek(table)
        files = {raw.partition(b"\0")[0].decode("ascii"): (start, length, flags)
                 for raw, start, length, flags in struct.iter_unpack("<48sIII", f.read(size))}
        attract_clips(f, files, target)
        mapmaker(image, f, files, target)
        # lvCreateTileSetSetup and lvGetPropNum use the custom level ID
        # and choose bag and armour models by tile theme.
        with (target / "mapplay.xmp").open("wb") as out:
            out.write(struct.pack("<4s2f", b"XMP4", *image.read("2f", 0x3ae770)))
            for table in (0x3a1470, 0x3a1490, 0x3a14b0):
                for pc in image.read("5I", table):
                    inst, = image.read("I", pc+4)
                    if inst >> 16 != 0x2402:
                        raise ValueError("Unexpected tile model selection")
                    out.write(struct.pack("<I", inst & 65535))
            for model in (240, 241):
                out.write(struct.pack("<48s", image.model(model)[2]))
            out.write(pickup_catalog(image, 100))
        map_routes(image, f, files, target)
        for number in range(1, 29):
            for story in (False, True):
                setup = image.setup(number, story)
                if setup is None:
                    continue
                pos, length, flags = files[f"pad/data/level{number}.raw"]
                if flags:
                    raise ValueError("Unsupported waypoint format")
                f.seek(pos)
                path = target / f"{'s' if story else 'a'}{number}.xlv"
                level_file(image, number, story, setup, f.read(length), path,
                           boxes.get(f"bg/level{number}/level{number}.raw", {}))
                if story:
                    missions.add(number)
                    continue
                modes = 0
                teams = [0, 0]
                for j in range(setup[9]):
                    flags, _, roles = image.read("3I", setup[8]+16*j)
                    if roles & 2:
                        modes |= flags & 63
                    # Per-mode team starts for humans and bots, in two bytes.
                    for index, flag in enumerate((2, 16)):
                        if flags & flag:
                            if roles & 2:
                                teams[index] |= (roles >> 2) & 15
                            if roles & 1:
                                teams[index] |= (roles & 60) << 2
                # arcade_pageTick uses the setup header for the menu.
                # Bank has KnockOut spawn points but does not offer the mode.
                modes &= setup[0] & 63
                if not setup[13]:
                    modes &= ~8
                if number not in LAST_STAND:
                    modes &= ~32
                if modes:
                    title, = image.read("I", 0x333920+24*(number-1))
                    pointer, = image.read("I", 0x313750+4*title)
                    pos = image.offset(pointer)
                    label = image.data[pos:image.data.index(b"\0", pos)]
                    if not 0 < len(label) < 32 or not all(32 <= b < 127 for b in label):
                        raise ValueError("Invalid arcade arena name")
                    modes |= teams[0] << 8 | teams[1] << 16
                    arenas[number] = struct.pack("<II32s", number, modes, label)
    challenges(image, target)
    last_stand_briefings(image, target)
    with (target / "arcade.xar").open("xb") as out:
        out.write(struct.pack("<4sI", b"XAR8", len(arenas)))
        out.writelines(arcade_directory(image, arenas))
        order = []
        for index in range(9):
            title, number, first, second = image.read("4H", 0x32c338+8*index)
            if number not in missions or max(first, second) >= 80 or first == second:
                raise ValueError("Invalid campaign entry")
            missions.remove(number)
            order.append(number)
            pointer, = image.read("I", 0x313750+4*title)
            pos = image.offset(pointer)
            label = image.data[pos:image.data.index(b"\0", pos)]
            if not 0 < len(label) < 32 or not all(32 <= b < 127 for b in label):
                raise ValueError("Invalid campaign name")
            # Mission order follows the nine StoryGetBriefing text entries.
            pointer, = image.read("I", 0x313750+4*(1122+index))
            pos = image.offset(pointer)
            lines = image.data[pos:image.data.index(b"\0", pos)].splitlines()
            if len(lines) != 2 or any(not 0 < len(s) < 40 or
                                      not all(32 <= c < 127 for c in s) for s in lines):
                raise ValueError("Invalid campaign objective")
            out.write(struct.pack("<HBB32s40s40s", number, first, second, label, *lines))
        # fxSelectCharRight traverses this order, skipping chrPlayable failures.
        roster = image.read("64B", 0x3536b0)
        if len(set(roster)) != 64 or max(roster) >= 80:
            raise ValueError("Invalid character order")
        selection_previews(image, roster, target)
        for character in roster:
            title, = image.read("H", 0x3650e0+44*character)
            pointer, = image.read("I", 0x313750+4*title)
            pos = image.offset(pointer)
            name = image.data[pos:image.data.index(b"\0", pos)].strip()
            if not 0 < len(name) < 24 or any(c < 32 or c > 126 for c in name):
                raise ValueError("Invalid character name")
            kind, key, comparison, ticks = image.read("4I", 0x3331d8+16*character)
            difficulty = 0
            if kind == 2:
                key, difficulty = order.index(key >> 16), key & 65535
                if difficulty > 2 or (comparison, bool(ticks)) not in ((2, False), (0, True)):
                    raise ValueError("Invalid character mission condition")
            elif kind == 6:
                if key >= 27 or comparison != 2 or ticks:
                    raise ValueError("Invalid character challenge condition")
            elif kind not in (1, 3, 4, 5) or key or comparison or ticks:
                raise ValueError("Invalid character unlock")
            out.write(struct.pack("<4BI24s", character, kind, key, difficulty, ticks, name))
        # botsetInit uses ten character IDs per preset. botsetAvail has
        # separate solo clear and challenge requirements from chrPlayable.
        for i in range(8):
            members = image.read("10I", 0x333f24+44*i)
            if not set(members).issubset(roster):
                raise ValueError("Unknown preset bot")
            kind, key = 1, 0
            if i:
                kind, key, comparison, ticks = image.read("4I", 0x3337d8+16*i)
                if kind not in (2, 6) or comparison != 2 or ticks:
                    raise ValueError("Unsupported bot set unlock")
                if kind == 2:
                    if key & 65535:
                        raise ValueError("Unexpected bot set difficulty")
                    key = order.index(key >> 16)
            out.write(struct.pack("<12B", kind, key, *members))
        # chrAvail dispatches the five bonus characters in this order.
        for index in (0, 2, 3, 4, 1):
            kind, key, comparison, ticks = image.read("4I", 0x3336d8+16*index)
            if kind != 6 or key >= 27 or comparison != 2 or ticks:
                raise ValueError("Invalid bonus bot condition")
            out.write(bytes([key]))
        # frontmpgGetGunComboNum indexes rows 9 through 17 for Arcade.
        for choice in range(1, 33):
            title, = image.read("H", 0x3690f8+8*choice+6)
            pointer, = image.read("I", 0x313750+4*title)
            pos = image.offset(pointer)
            name = image.data[pos:image.data.index(b"\0", pos)].strip()
            if not 0 < len(name) < 24 or any(c < 32 or c > 126 for c in name):
                raise ValueError("Invalid weapon name")
            out.write(struct.pack("<24s", name))
        for preset in range(9, 18):
            items = image.read("5I", 0x3340f8+20*preset)
            if not all(1 <= n <= (32 if preset == 17 else 31) for n in items):
                raise ValueError("Invalid arcade weapon set")
            out.write(bytes(items))
        kind, key, comparison, ticks = image.read("4I", 0x3a1b70)
        if kind != 6 or key >= 27 or comparison != 2 or ticks:
            raise ValueError("Invalid Brick challenge")
        out.write(bytes([key]))


if __name__ == "__main__":
    build(Path(sys.argv[1]), Path(sys.argv[2]))
