"""Convert the disc's object and room meshes into independent Xbox draw buffers."""
from pathlib import Path
import struct
import math
import sys


def entries(path):
    with path.open("rb") as f:
        magic, offset, size = struct.unpack("<4sII", f.read(12))
        if magic != b"P4CK" or size % 60 or offset + size > path.stat().st_size:
            raise ValueError(f"Invalid directory in {path}")
        f.seek(offset)
        for raw, start, length, flags in struct.iter_unpack("<48sIII", f.read(size)):
            name = raw.partition(b"\0")[0].decode("ascii")
            if name == "ob/zzz.raw" and length == 0:
                continue
            if flags or not length or start + length > path.stat().st_size:
                raise ValueError(f"Invalid mesh entry {name}")
            f.seek(start)
            yield name, f.read(length)


def align(buf, multiple):
    buf.extend(bytes(-len(buf) % multiple))
    return len(buf)


def objects(data):
    textures, root, portals = struct.unpack_from("<3I", data)
    if not portals:
        yield 0, textures, root
        return
    # Room zero is the exterior sentinel. Both tiles and levels use this table.
    for room, pos in enumerate(range(root + 44, portals - 3, 44), 1):
        obj, = struct.unpack_from("<I", data, pos)
        if not obj:
            break
        yield room, textures, obj


def vertex(data, streams, i, mode, palette, world_space):
    _, xyz, tex, rgba, bone, normal = streams
    pos = data[xyz + 12*i:xyz + 12*i + 12]
    r, g, b, a = struct.unpack_from("<4B", data, rgba + 4*i)
    color = bytes((b, g, r, a))
    uv = tex + 16*i
    if mode == 2:  # reflection vector in place of texture coordinates
        if world_space:
            # Static room normals are already in world space. Bake the
            # sphere map with the same unit divisor as the reflection shader.
            x, z = struct.unpack_from("<f4xf", data, uv)
            return pos + struct.pack("<3f", (x+1)*0.5, (z+1)*0.5, 1.0) + color
        return pos + data[uv:uv+12] + color
    stq = data[uv:uv+12]
    if not (struct.unpack_from("<I", stq, 8)[0] & 0x7fffffff):
        stq = stq[:8] + struct.pack("<f", 1.0)
    if mode == 0:
        return pos + stq + color
    lit = pos + data[normal + 12*i:normal + 12*i + 12] + color + stq
    if mode == 3:
        return lit
    joint, = struct.unpack_from("<I", data, bone + 4*i)
    # Shader addresses a four-register matrix per local palette slot.
    return lit + struct.pack("<f", 4.0 * palette.index(joint))


def batches(data, cursor, streams):
    while True:
        material, first, count, start, n, mode = struct.unpack_from("<6i", data, cursor)
        cursor += 24
        if mode < 0:
            return
        if mode not in (0, 2, 3, 4) or min(first, start) < 0 or not 0 < count <= n <= 65535:
            raise ValueError(f"Invalid mesh group at {cursor-24:#x}")
        lengths = []
        for i in range(first, first + count):
            size, flags, attributes = struct.unpack_from("<3I", data, streams[0] + 16*i)
            if flags != 0x302e4000 or attributes != 0x412 or (size & 32767) < 3:
                raise ValueError(f"Unsupported primitive at {cursor-24:#x}")
            lengths.append(size & 32767)
        if sum(lengths) != n:
            raise ValueError("Strip sizes do not match vertex range")
        yield material, mode, start, lengths


def rig(data, base, parts, joints):
    # Assign channels in hierarchy order. Type 3 references geometry from
    # another branch. Type 2 takes its final matrix from the child.
    if not 1 <= joints <= 128 or parts > 128:
        return bytes(4)
    nodes = [struct.unpack_from("<5b", data, base+80*i) for i in range(parts)]
    pending, visited, bones, copies = [(0, -1)], set(), [], []
    while pending:
        i, parent = pending.pop()
        if i < 0:
            continue
        if i >= parts or i in visited:
            return bytes(4)
        visited.add(i)
        kind, slot, _, child, sibling = nodes[i]
        pending.append((sibling, parent))
        if kind == 3:
            continue
        if kind == 0:
            bones.append((len(bones), slot, parent))
            parent = len(bones)-1
        elif kind == 2:
            if not 0 <= child < parts or nodes[child][0] != 0:
                return bytes(4)
            copies.append((255, slot, nodes[child][1]))
        pending.append((child, parent))
    rows = bones+copies
    if len(bones)>24 or sorted(row[1] for row in rows) != list(range(joints)):
        return bytes(4)
    return struct.pack("<I", len(rows)) + b"".join(struct.pack("<BBh", *row) for row in rows)


def characters(folder):
    image = (folder.parent / "SLUS_200.90").read_bytes()
    ph, = struct.unpack_from("<I", image, 28)
    stride, count = struct.unpack_from("<HH", image, 42)
    segments = [struct.unpack_from("<5I", image, ph+i*stride) for i in range(count)]

    def address(a):
        for kind, pos, start, _, size in segments:
            if kind == 1 and start <= a < start+size:
                return pos+a-start
        raise ValueError("Invalid character table")

    skeletons = {}
    for name, data in entries(folder / "ANIM.PAK"):
        if name not in ("anim/data/male_skeleton.raw", "anim/data/newanims/fskel.raw"):
            continue
        if struct.unpack_from("<3I", data) != (1, 1, 18):
            raise ValueError("Invalid reference pose")
        if any(struct.unpack_from("<I", data, 68+i*32)[0] for i in range(18)):
            raise ValueError("Reference pose must be static")
        skeletons[int(name.endswith("fskel.raw"))] = [
            struct.unpack_from("<7f", data, 64+18*32+i*32) for i in range(18)]
    result = {}
    for i in range(80):
        model, _, female, height, crouch, inset, radius, _, scale = struct.unpack_from(
            "<3I6f", image, address(0x3650e0+44*i+8))
        name, = struct.unpack_from("<I", image, address(0x3590c0+28*model+12))
        start = address(name)
        key = image[start:image.index(b"\0", start)].removeprefix(b"host0:")
        if len(key)>47 or not key.startswith(b"ob/"):
            raise ValueError("Invalid character asset")
        result[key.decode("ascii")] = (i, female, scale, skeletons[female])
    return result


def bind_pose(hierarchy, character):
    _, female, scale, skeleton = character
    count, = struct.unpack_from("<I", hierarchy)
    if count < 18:
        raise ValueError("Character has no complete palette")
    matrices, slots = [], [None]*count
    for channel, slot, parent in struct.iter_unpack("<BBh", hierarchy[4:]):
        if channel == 255:
            slots[slot] = slots[parent]
            continue
        tx, ty, tz, x, y, z, w = skeleton[channel]
        k = 2/(x*x+y*y+z*z+w*w)
        rows = [(1-k*(y*y+z*z), k*(x*y+w*z), k*(x*z-w*y)),
                (k*(x*y-w*z), 1-k*(x*x+z*z), k*(y*z+w*x)),
                (k*(x*z+w*y), k*(y*z-w*x), 1-k*(x*x+y*y)),
                (tx*scale, ty*scale, tz*scale)]
        if parent >= 0:
            base = matrices[parent]
            rows = [tuple(sum(v[j]*base[j][axis] for j in range(3)) +
                          (base[3][axis] if i==3 else 0) for axis in range(3))
                    for i, v in enumerate(rows)]
        matrices.append(rows)
        slots[slot] = rows
    if len(matrices)!=18 or any(m is None for m in slots):
        raise ValueError("Incomplete skeleton mapping")
    return slots


def localize(vertices, begin, count, stride, palette, pose, clouds, channels):
    # A draw uses just one palette. Convert shared vertices exactly once
    # after indexing, retaining the original model-space culling bounds.
    for p in range(begin, begin+count*stride, stride):
        index = int(struct.unpack_from("<f", vertices, p+40)[0]/4) if stride==44 else 0
        slot = palette[index]
        if not 0 <= slot < len(pose):
            raise ValueError("Missing character joint")
        if stride==44:
            # Each vertex directly addresses three world-space columns.
            # Copied joints share the same channel as their source.
            struct.pack_into("<f", vertices, p+40, 35+3*channels[slot])
        m = pose[slot]
        x, y, z = struct.unpack_from("<3f", vertices, p)
        x, y, z = x-m[3][0], y-m[3][1], z-m[3][2]
        point = tuple(x*a+y*b+z*c for a,b,c in m[:3])
        struct.pack_into("<3f", vertices, p, *point)
        clouds[index].append(point)
        if stride>=40:
            x, y, z = struct.unpack_from("<3f", vertices, p+12)
            struct.pack_into("<3f", vertices, p+12, *(x*a+y*b+z*c for a,b,c in m[:3]))


def ambient_index(draws, vertices, indices):
    """Index opaque surfaces for both lighting and projected decals."""
    faces = []
    for pos in range(0, len(draws), 32):
        vb, ib, _, count, mode, layer = struct.unpack_from("<IIHHBB", draws, pos+16)
        if layer:
            continue
        stride = {0: 28, 1: 28, 2: 28, 3: 40, 5: 44}[mode]
        for first in range(0, count, 3):
            tri = struct.unpack_from("<3H", indices, ib+2*first)
            a, b, c = [struct.unpack_from("<f4xf", vertices, vb+i*stride) for i in tri]
            # Vertical surfaces have zero XZ area but receive wall marks.
            # Only repeated indices are certainly degenerate in 3D.
            if len(set(tri)) < 3:
                continue
            faces.append((*map(min, zip(a,b,c)), *map(max, zip(a,b,c)), pos//32, first))
    nodes, refs = bytearray(), bytearray()

    def split(group):
        left = min(t[0] for t in group)
        top = min(t[1] for t in group)
        right = max(t[2] for t in group)
        bottom = max(t[3] for t in group)
        offset = len(nodes)
        nodes.extend(bytes(24))
        start = len(refs)//4
        if len(group) <= 8:
            for face in group:
                refs.extend(struct.pack("<HH", *face[4:]))
        else:
            axis = int(bottom-top > right-left)
            group.sort(key=lambda t: t[axis]+t[axis+2])
            mid = len(group)//2
            split(group[:mid])
            split(group[mid:])
            start = 0xffffffff
        end = len(nodes)//24
        if end >= 1 << 28:
            raise ValueError("Room index overflow")
        leaf = len(group) if start != 0xffffffff else 0
        struct.pack_into("<4fII", nodes, offset, left, top, right, bottom,
                         end | (leaf << 28), start)
    if faces:
        split(faces)
    return struct.pack("<II", len(nodes)//24, len(faces)) + nodes + refs


def actor_geometry(draws, vertices, indices, hierarchy, skeleton):
    """Share one joint-addressed vertex pool across the entire character."""
    pool, packed, contacts = {}, bytearray(), bytearray()
    groups = {}
    # The original part table selects these spans before contact conversion.
    # Only the opaque GPU traversal is reordered. Each translucent draw gets
    # its own span so later changes cannot alter the blend order.
    refs = []
    for tex, u, v, flags, vb, ib, count, size, shader, layer, _ in struct.iter_unpack(
            "<4I2I2H2BH", draws):
        if shader != 5:
            raise ValueError("Character needs a joint-addressed vertex layout")
        key = layer, (tex, u, v, flags), len(refs) if layer else 0
        ids = groups.setdefault(key, [])
        remap = []
        for i in range(vb, vb+count*44, 44):
            row = bytes(vertices[i:i+44])
            if row not in pool:
                pool[row] = len(pool)
                packed.extend(row)
            remap.append(pool[row])
        refs.append((key, len(ids), size))
        ids.extend(remap[i] for i, in struct.iter_unpack("<H", indices[ib:ib+2*size]))
    if not pool or len(pool) > 65535 or len(refs) > 65535:
        raise ValueError("Invalid character pool size")
    batches, elements = bytearray(), bytearray()
    # Stable pass ordering keeps the first appearance of each material.
    slots = {key: i for i, key in enumerate(sorted(groups, key=lambda k: k[0]))}
    for key in slots:
        layer, material, _ = key
        ids = groups[key]
        if len(ids) > 65535:
            raise ValueError("Character material exceeds index limit")
        batches.extend(struct.pack("<4I2I2H2BH", *material, 0, align(elements, 4),
                                   len(pool), len(ids), 5, layer, 0))
        elements.extend(struct.pack(f"<{len(ids)}H", *ids))
    # Build a separate, source-ordered CPU topology. Each block poses at
    # most 64 points. UV seams with identical positions and joints can use
    # the same contact point even when their GPU vertices differ.
    outputs = [output for _, output, _ in struct.iter_unpack("<BBh", skeleton[4:])]
    blocks, payload = [], bytearray()
    for pos in range(0, len(hierarchy), 16):
        first, count = struct.unpack_from("<HH", hierarchy, pos+12)
        start = len(blocks)
        for key, base, size in refs[first:first+count]:
            ids = groups[key]
            cursor = base
            while cursor < base+size:
                begin = cursor
                points, rows, corners = {}, bytearray(), bytearray()
                while cursor < base+size:
                    triangle = []
                    for index in ids[cursor:cursor+3]:
                        address, = struct.unpack_from("<f", packed, 44*index+40)
                        joint = outputs[(int(address)-35)//3]
                        point = bytes(packed[44*index:44*index+12]), joint
                        triangle.append((point, index))
                    if len(points) > 61 and len(points.keys() | {p for p, _ in triangle}) > 64:
                        break
                    for point, index in triangle:
                        if point not in points:
                            points[point] = len(points)
                            rows.extend(struct.pack("<HB", index, point[1]))
                        corners.append(points[point])
                    cursor += 3
                blocks.append((slots[key], begin, cursor-begin, len(points), len(payload)))
                payload.extend(rows)
                payload.extend(corners)
        if len(blocks) > 65535:
            raise ValueError("Too many character contact blocks")
        struct.pack_into("<HH", hierarchy, pos+12, start, len(blocks)-start)
    for draw, first, count, points, offset in blocks:
        contacts.extend(struct.pack("<4HI", draw, first, count, points, 12*len(blocks)+offset))
    contacts.extend(payload)
    return batches, packed, elements, contacts


def draw_packets(draws, indices):
    """Reserve command headers around the shared Xbox index stream."""
    packets = bytearray()
    for pos in range(0, len(draws), 32):
        offset, _, count = struct.unpack_from("<IHH", draws, pos+20)
        if not count or count % 3 or offset+2*count > len(indices):
            raise ValueError("Invalid draw span")
        struct.pack_into("<I", draws, pos+20, len(packets))
        packets.extend(bytes(29*4))
        pairs = count//2
        for first in range(0, pairs, 2046):
            packets.extend(bytes(4))
            packets.extend(indices[offset+4*first:offset+4*min(pairs, first+2046)])
        if count & 1:
            last, = struct.unpack_from("<H", indices, offset+4*pairs)
            packets.extend(struct.pack("<II", 0, last))
        packets.extend(bytes(3*4))
    return packets


def room_sections(ordered, vertices, indices):
    """Bound consecutive opaque triangles without reordering depth ties."""
    draws, parts, boxes = bytearray(), bytearray(), bytearray()
    first, points = 0, []
    limit = 128 * 3

    def finish():
        nonlocal first
        if not points:
            return
        axes = tuple(zip(*points))
        boxes.extend(struct.pack("<6f", *(fn(axis) for fn in (min, max) for axis in axes)))
        parts.extend(struct.pack("<12xHH", first, len(draws)//32-first))
        first = len(draws)//32
        points.clear()

    for pos in range(0, len(ordered), 32):
        record = ordered[pos:pos+32]
        if record[29]:
            # Translucency and breakable panes share the final part.
            finish()
            struct.pack_into("<H", record, 30, len(parts)//16)
            draws.extend(record)
            continue
        vb, ib, _, count = struct.unpack_from("<IIHH", record, 16)
        if not count or count % 3:
            raise ValueError("Invalid opaque room draw")
        # Prefer material boundaries when the current section is nearly full.
        if len(points) >= 3*limit//4 and len(points)+count > limit:
            finish()
        while count:
            take = min(count, limit-len(points))
            for index in struct.unpack_from(f"<{take}H", indices, ib):
                points.append(struct.unpack_from("<3f", vertices, vb+28*index))
            struct.pack_into("<I", record, 20, ib)
            struct.pack_into("<H", record, 26, take)
            struct.pack_into("<H", record, 30, len(parts)//16)
            draws.extend(record)
            ib += 2*take
            count -= take
            if len(points) == limit:
                finish()
    finish()
    # Store leaves first, then the union of each consecutive eight boxes.
    # The last tier fits in one group. The Xbox derives offsets from the
    # section count and needs no per-node child pointers or draw remapping.
    level = list(struct.iter_unpack("<6f", boxes))
    while len(level) > 8:
        parents = []
        for first in range(0, len(level), 8):
            axes = zip(*level[first:first+8])
            parent = tuple((min if k < 3 else max)(axis) for k, axis in enumerate(axes))
            boxes.extend(struct.pack("<6f", *parent))
            parents.append(parent)
        level = parents
    return draws, parts, boxes


def append_glass(data, textures, room, part, vertices, indices, draws, low, high):
    root, = struct.unpack_from("<I", data, 4)
    table, = struct.unpack_from("<I", data, root + room*44 + 16)
    previous, group, count = None, 0, 0
    while table:
        pane, = struct.unpack_from("<I", data, table)
        if not pane:
            break
        table += 4
        damage, slot, reflection, corners = struct.unpack_from("<fIII", data, pane)
        if damage != 0 or reflection > 1 or corners != 4:
            raise ValueError("Invalid room glass")
        texture = struct.unpack_from("<3I", data, textures + slot*16)
        if previous != texture or count == 32:
            previous, count = texture, 0
            group += 1
            draws.extend(struct.pack("<4I2I2H2BH", *texture, group, align(vertices, 16),
                                     align(indices, 4), 0, 0, 1, 1, part))
        for corner in (1, 0, 2, 3):
            x, y, z, s, t, q = struct.unpack_from("<6f", data, pane+16+40*corner)
            for axis, value in enumerate((x, y, z)):
                low[axis] = min(low[axis], value)
                high[axis] = max(high[axis], value)
            if reflection:
                s, t, q = (s+1)*.5, (q+1)*.5, 1.
            vertices.extend(struct.pack("<6fI", x, y, z, s, t, q, 0x7f7f7f7f))
        indices.extend(struct.pack("<6H", *(4*count+i for i in (0,1,2,2,1,3))))
        count += 1
        struct.pack_into("<HH", draws, len(draws)-8, count*4, count*6)
    return group


def mesh(data, textures, obj, character=None, room=0, world_space=False, tile=False):
    parts, joints, lighting = struct.unpack_from("<3I", data, obj)
    if world_space and (joints or lighting):
        raise ValueError("Room requires a model transform or dynamic lighting")
    base = obj - parts * 80
    if base < 0 or not parts:
        raise ValueError("Invalid part table")
    skeleton = rig(data, base, parts, joints)
    pose = bind_pose(skeleton, character) if character and joints>1 else None
    shapes = bytearray()
    channels = {}
    if pose:
        for channel, slot, parent in struct.iter_unpack("<BBh", skeleton[4:]):
            channels[slot] = channels[parent] if channel == 255 else channel
    vertices, indices, hierarchy, draws = (bytearray() for _ in range(4))
    room_pool = {}
    low, high = [float("inf")]*3, [float("-inf")]*3
    for part in range(parts):
        clouds = [[], [], []]
        p = base + part * 80
        kind, joint, parent, child, sibling, link, flags, extra = struct.unpack_from("<6b2B", data, p)
        palette = [joint, -1, -1]
        if kind in (1, 2, 3):
            if not 0 <= parent < parts or not 0 <= child < parts:
                raise ValueError("Invalid joint reference")
            palette = [struct.unpack_from("<b", data, base + slot*80 + 1)[0]
                       for slot in (parent, child)] + [joint]
        first_draw = len(draws) // 32
        for layer in (0, 1):
            cursor, = struct.unpack_from("<I", data, p + 8 + layer*4)
            if not cursor:
                continue
            streams = struct.unpack_from("<6I", data, p + 20 + layer*24)
            # Static geometry shares a world-space pool across both passes.
            # Moving models still need their own local pose before packing.
            previous = None
            first_layer_draw = len(draws)
            unique = {}
            ib = 0
            for material, mode, start, lengths in batches(data, cursor, streams):
                if material < -1:
                    raise ValueError("Invalid texture slot")
                texture = (struct.unpack_from("<4I", data, textures + material*16)
                           if material >= 0 else (0xffffffff, 0, 0, 0))
                if world_space and mode not in (0, 2):
                    raise ValueError("Invalid world-space room draw")
                if mode == 4 and not pose:
                    raise ValueError("Multi-joint draw requires a character palette")
                shader = 1 if world_space else 5 if pose and mode in (3, 4) else mode
                if world_space:
                    # Texture byte 12 selects the impact sound family. Keep the
                    # lower bits for glass IDs and the map editor's seal mask.
                    family = texture[3] & 255
                    if family > 34:
                        raise ValueError("Invalid room impact family")
                    tag = family << 24
                    if tile:
                        seal, = struct.unpack_from("<H", data, p+68)
                        if seal > 255:
                            raise ValueError("Invalid tile seal")
                        tag |= 0x80000000 | seal << 16
                    texture = (*texture[:3], tag)
                key = (texture, mode)
                added = 3 * (sum(lengths) - 2 * len(lengths))
                if added > 65535:
                    raise ValueError("Draw exceeds Xbox index count")
                if (previous != key or len(unique) + sum(lengths) > 65535
                        or (len(indices)-ib)//2 + added > 65535):
                    previous = key
                    unique = room_pool if world_space else {}
                    vb = 0 if world_space else align(vertices, 16)
                    ib = align(indices, 4)
                    draws.extend(struct.pack("<4I2I2H2BH", *texture, vb, ib, 0, 0, shader, layer, part))
                stride = {0: 28, 1: 28, 2: 28, 3: 40, 5: 44}[shader]
                for length in lengths:
                    strip = []
                    for i in range(start, start + length):
                        row = vertex(data, streams, i, mode, palette, world_space)
                        if tile and mode == 2:
                            # A zero divisor is reserved for reflection coordinates.
                            # Restore one after rotating the vector at map load.
                            row = row[:20] + bytes(4) + row[24:]
                        if shader==5 and mode==3:
                            row += bytes(4)
                        if len(row) != stride:
                            raise ValueError("Short vertex")
                        index = unique.get(row)
                        if index is None:
                            index = len(unique)
                            if index >= 65535:
                                raise ValueError("Vertex pool exceeds Xbox draw range")
                            unique[row] = index
                            vertices.extend(row)
                            for axis, value in enumerate(struct.unpack_from("<3f", row)):
                                low[axis] = min(low[axis], value)
                                high[axis] = max(high[axis], value)
                        strip.append(index)
                    start += length
                    for i in range(2, length):
                        a, b, c = strip[i-2:i+1]
                        if i & 1:
                            a, b = b, a
                        indices.extend(struct.pack("<3H", a, b, c))
                struct.pack_into("<HH", draws, len(draws)-8, len(unique), (len(indices)-ib)//2)
            if pose:
                for offset in range(first_layer_draw, len(draws), 32):
                    start, = struct.unpack_from("<I", draws, offset+16)
                    count, = struct.unpack_from("<H", draws, offset+24)
                    width = {0: 28, 2: 28, 5: 44}[draws[offset+28]]
                    localize(vertices, start, count, width, palette, pose, clouds, channels)
        region = 0
        if pose:
            # Store one enclosing sphere per used palette slot. Taking the
            # union of their boxes also encloses triangles spanning joints.
            for cloud in clouds:
                if not cloud:
                    shapes.extend(struct.pack("<4f", 0, 0, 0, -1))
                    continue
                center = tuple((min(axis)+max(axis))*0.5 for axis in zip(*cloud))
                radius = max(math.dist(center, point) for point in cloud)
                shapes.extend(struct.pack("<4f", *center, radius+0.0001))
            channel = channels[palette[1] if kind in (1, 2, 3) else joint]
            region = (1,1,1,3,3,3,3,4,4,4,4,2,5,5,5,6,6,6)[channel]
        hierarchy.extend(struct.pack("<6b2B3bBHH", kind, joint, parent, child, sibling, link,
                                     flags, extra, *palette, region, first_draw, len(draws)//32 - first_draw))
    if world_space:
        # Keep source order within each pass. A room has one transform
        # and needs no part boundaries between consecutive materials.
        ordered = bytearray()
        for layer in (0, 1):
            for pos in range(0, len(draws), 32):
                if draws[pos+29] == layer:
                    ordered.extend(draws[pos:pos+32])
                    struct.pack_into("<H", ordered, len(ordered)-8, len(room_pool))
                    struct.pack_into("<H", ordered, len(ordered)-2, 0)
        draws, hierarchy, boxes = room_sections(ordered, vertices, indices)
    if shapes:
        draws, vertices, indices, spatial = actor_geometry(draws, vertices, indices, hierarchy, skeleton)
    else:
        spatial = ambient_index(draws, vertices, indices) if room else bytes(8)
    if world_space:
        spatial += boxes
        parts = len(hierarchy)//16
        append_glass(data, textures, room, parts, vertices, indices, draws, low, high)
        first = next((i//32 for i in range(0, len(draws), 32) if draws[i+29]), len(draws)//32)
        hierarchy.extend(struct.pack("<12xHH", first, len(draws)//32-first))
        parts += 1
    indices = draw_packets(draws, indices)
    result = bytearray(32) + hierarchy + draws
    result.extend(skeleton)
    result.extend(struct.pack("<6f", *(low+high)) if vertices else bytes(24))
    result.extend(struct.pack("<I", len(shapes)//48))
    result.extend(shapes)
    if shapes:
        # Include every per-part sphere, even those on copied palette slots.
        # The bound then contains the exact posed box before any rotations.
        reach = max(math.hypot(x, y, z)+radius
                    for x, y, z, radius in struct.iter_unpack("<4f", shapes) if radius >= 0)
        result.extend(struct.pack("<f", reach))
    result.extend(spatial)
    vb = align(result, 64)
    result.extend(vertices)
    ib = align(result, 64)
    result.extend(indices)
    struct.pack_into("<8I", result, 0, parts, joints, lighting, len(draws)//32,
                     vb, len(vertices), ib, len(indices))
    return result


def light_index(lights):
    """Store three independent strip tables in authored light order."""
    positions = list(struct.iter_unpack("<3f16x", lights))
    if not positions:
        return bytes(24), b""
    words = (len(positions) + 31) // 32
    axes, masks = bytearray(), bytearray()
    for coords in zip(*positions):
        # Two positions less than 20 units apart cannot differ by more
        # than five four-unit cells. Retain the boundary cells in full.
        cells = [math.floor(value * 0.25) for value in coords]
        first = min(cells) - 5
        count = max(cells) + 6 - first
        if count * words > 1024 * 1024 // 4:
            raise ValueError("Invalid level light extent")
        axes.extend(struct.pack("<iI", first, count))
        table = [0] * count
        for i, cell in enumerate(cells):
            for row in range(cell-first-5, cell-first+6):
                table[row] |= 1 << i
        for row in table:
            masks.extend(row.to_bytes(4 * words, "little"))
    return axes, masks


def graph(data):
    """One shared room graph. Room and portal numbers are one-based."""
    _, root, portals = struct.unpack_from("<3I", data)
    rooms, edges, faces, points = (bytearray() for _ in range(4))
    lights = bytearray()
    for room, _, obj in objects(data):
        parts, = struct.unpack_from("<I", data, obj)
        for part in range(obj-80*parts, obj, 80):
            sources, offset = struct.unpack_from("<b9xI", data, part+6)
            for index in range(sources):
                if len(lights) >= 300*28:
                    break
                at = offset + index*152
                directional, = struct.unpack_from("<h", data, at+6)
                center = struct.unpack_from("<3f", data, at+68)
                normal = struct.unpack_from("<3f", data, at+128)
                blue, green, red = struct.unpack_from("<3B", data, at+141)
                lights.extend(struct.pack("<6f4B", *center, *normal, red, green, blue,
                                          int(bool(directional))))
        pos = root + room*44
        links = struct.unpack_from("<I", data, pos + 4)[0]
        count = struct.unpack_from("<I", data, links)[0] if links else 0
        rooms.extend(data[pos+20:pos+44])
        rooms.extend(struct.pack("<II", len(edges)//4, count))
        if count:
            edges.extend(data[links+4:links+4+count*4])
    for i in range(portals+4, len(data), 4):
        offset, = struct.unpack_from("<I", data, i)
        if not offset:
            break
        a, b, x, y, z, n, flags = struct.unpack_from("<ii3fHH", data, offset)
        if not 3 <= n <= 64:
            raise ValueError("Invalid portal polygon")
        polygon = data[offset+24:offset+24+12*n]
        axes = list(zip(*struct.iter_unpack("<3f", polygon)))
        faces.extend(struct.pack("<ii3fIHH6f", a, b, x, y, z, len(points)//12, n, flags,
                                 *map(min, axes), *map(max, axes)))
        points.extend(polygon)
    axes, masks = light_index(lights)
    result = (struct.pack("<4s5I", b"XRG3", len(rooms)//32, len(edges)//4, len(faces)//52,
                          len(points)//12, len(lights)//28)
              + axes + rooms + edges + faces + points + lights + masks)
    if len(result) > 1024 * 1024:
        raise ValueError("Room graph exceeds Xbox allocation")
    return result


def collision_tree(leaves):
    """Preorder escape links preserve first-contact priority without a runtime stack."""
    nodes = bytearray()

    def emit(start, stop):
        offset = len(nodes)
        nodes.extend(bytes(36))
        if stop == start+1:
            bounds, first, room, count = leaves[start]
        else:
            mid = (start+stop)//2
            a, b = emit(start, mid), emit(mid, stop)
            bounds = tuple((min if i < 3 else max)(a[i], b[i]) for i in range(6))
            first = room = count = 0
        struct.pack_into("<6fIIHH", nodes, offset, *bounds, len(nodes)//36, first, room, count)
        return bounds

    if leaves:
        emit(0, len(leaves))
    return nodes


def collision(data):
    """Flatten each room's ordered surfaces and bake floor planes for Xbox queries."""
    root, = struct.unpack_from("<I", data, 4)
    floors, walls, points = (bytearray() for _ in range(3))
    ground_nodes, wall_nodes = [], []
    rooms = 0

    def records(offset):
        if offset:
            for p in range(offset, len(data)-3, 4):
                item, = struct.unpack_from("<I", data, p)
                if not item:
                    return
                yield item
            raise ValueError("Unterminated surface list")

    def single(v):
        return struct.unpack("<f", struct.pack("<f", v))[0]

    for room, _, _ in objects(data):
        rooms += 1
        floor_list, wall_list = struct.unpack_from("<II", data, root + 44*room + 8)
        ground, barriers = [], []
        first = len(floors)//28, len(walls)//28
        for p in records(floor_list):
            count, mask, flags = struct.unpack_from("<IHH", data, p)
            if not 3 <= count <= 65535:
                raise ValueError("Bad floor polygon")
            xyz = [struct.unpack_from("<3f", data, p+8+12*j) for j in range(count)]
            ground.append(xyz)
            a, b, c = xyz[:3]
            # Round in the authored plane calculation order at shared edges.
            u = [single(y-x) for x, y in zip(a, b)]
            v = [single(y-x) for x, y in zip(b, c)]
            normal = [single(single(u[i]*v[j])-single(u[j]*v[i]))
                      for i, j in ((1, 2), (2, 0), (0, 1))]
            if not normal[1]:
                raise ValueError("Vertical floor plane")
            x, y, z = [single(k*l) for k, l in zip(normal, a)]
            constant = single(single(x+y)+z)
            if all(pt[1] == a[1] for pt in xyz):
                flags |= 16
                constant = a[1]
            floors.extend(struct.pack("<I3H2x4f", len(points)//8, count, mask, flags,
                                      *normal, constant))
            for x, _, z in xyz:
                points.extend(struct.pack("<2f", x, z))
        for p in records(wall_list):
            mask, flags, x, low, z, high, ex, ey, ez, top = struct.unpack_from("<HH8f", data, p)
            if (ey, top) != (low, high) or (x, z) == (ex, ez):
                raise ValueError("Bad vertical wall")
            walls.extend(struct.pack("<HH6f", mask, flags, x, z, ex, ez, low, high))
            barriers.append(((x, low, z), (ex, high, ez)))
        for group, base, leaves in zip((ground, barriers), first, (ground_nodes, wall_nodes)):
            for start in range(0, len(group), 8):
                batch = group[start:start+8]
                axes = list(zip(*(pt for polygon in batch for pt in polygon)))
                bounds = tuple(fn(axis) for fn in (min, max) for axis in axes)
                leaves.append((bounds, base+start, rooms, len(batch)))
    ground_tree, wall_tree = collision_tree(ground_nodes), collision_tree(wall_nodes)
    return (struct.pack("<4s6I", b"XCL2", rooms, len(floors)//28, len(walls)//28,
                        len(points)//8, len(ground_tree)//36, len(wall_tree)//36)
            + ground_tree + wall_tree + floors + walls + points)


def build(folder, output):
    directory = []
    roster = characters(folder)
    selected = {}
    with output.open("xb") as out:
        out.write(bytes(16))
        for archive in ("OB.PAK", "BG.PAK"):
            for name, data in entries(folder / archive):
                try:
                    if struct.unpack_from("<I", data, 8)[0]:
                        blob = graph(data)
                        out.write(bytes(-out.tell() % 2048))
                        directory.append((name.encode("ascii"), 0, out.tell(), len(blob)))
                        out.write(blob)
                        blob = collision(data)
                        out.write(bytes(-out.tell() % 2048))
                        directory.append((name.encode("ascii"), 0xffffffff, out.tell(), len(blob)))
                        out.write(blob)
                    for room, textures, obj in objects(data):
                        character = roster.get(name)
                        # Tiles have room graphs too, but their placement
                        # and orientation belong to the map that uses them.
                        tile = bool(room and name.startswith("ob/tile") and "/tile" in name[4:])
                        blob = mesh(data, textures, obj, character, room, tile=tile,
                                    world_space=room != 0 and (archive == "BG.PAK" or tile))
                        if character:
                            index, female, scale, _ = character
                            selected[index] = (name.encode("ascii"), female, scale)
                        out.write(bytes(-out.tell() % 2048))
                        directory.append((name.encode("ascii"), room, out.tell(), len(blob)))
                        out.write(blob)
                except (ValueError, struct.error, IndexError) as error:
                    raise ValueError(f"{name}: {error}") from error
        if not directory:
            raise ValueError("Empty geometry archive")
        offset = out.tell()
        for entry in sorted(directory):
            out.write(struct.pack("<48sIII4x", *entry))
        out.seek(0)
        out.write(struct.pack("<4sIII", b"XMS4", len(directory), offset, 64))
    with output.with_name("roster.xrc").open("xb") as out:
        out.write(struct.pack("<4sI", b"XRC1", 80))
        for i in range(80):
            out.write(struct.pack("<48sIf", *selected.get(i, (b"", 0, 0.0))))


if __name__ == "__main__":
    build(Path(sys.argv[1]), Path(sys.argv[2]))
