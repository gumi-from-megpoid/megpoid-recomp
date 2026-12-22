#!/usr/bin/env python3
"""The game's 3D models to glTF, for Blender and the like, and back.

    model.py export OBJ_MIG.BMD gumi.glb
    model.py import OBJ_MIG.BMD gumi.glb new/OBJ_MIG.BMD

The import takes the shape, the weights and the faces from the glTF file, and the bones and materials from
the model it is to stand in for, since the game's dances and textures go by them. Bones and materials are
found by the number their name starts with. Pictures stay files of their own: see README.md, "Mods".
"""
import base64, json, math, os, struct, sys, zlib

BONES_AT_ONCE = 8          # what the PSP's GPU blends between in one draw
MOST_VERTICES = 65535      # indices are 16 bits


# ---- the game's format: a header, then lists, each with a head that says how many ------------------------

class Model:
    """Raw heads and records, in the order of the file."""

    def __init__(self, data):
        if data[:15] != b"B3D OBJECT DATA":
            sys.exit("this is no model of the game")
        self.data, self.at = data, 0
        self.head = self.take(0x94)
        self.texture_head = self.take(20)
        self.textures = [self.take(32) for _ in range(self.texture_head[0])]
        self.material_head = self.take(20)
        self.materials = [self.take(20) for _ in range(u16(self.material_head, 0))]
        self.bone_head = self.take(20)
        self.bones = [self.take(128) for _ in range(u16(self.bone_head, 0))]
        self.group_head = self.take(20)
        self.groups = [self.take(16) for _ in range(u16(self.group_head, 0))]
        self.group_lists = [self.take(u16(g, 0) * 2) for g in self.groups]
        self.buffer_head = self.take(8)
        self.buffers = [self.take(20) for _ in range(u32(self.buffer_head, 0))]
        self.vertices = [self.take(u16(b, 2) * 60) for b in self.buffers]
        self.part_head = self.take(8)
        self.parts = [self.take(24) for _ in range(u32(self.part_head, 0))]
        self.indices, self.palettes = [], []
        for p in self.parts:
            self.indices.append(struct.unpack("<%dH" % u16(p, 4), self.take(u16(p, 4) * 2)))
            self.palettes.append(struct.unpack("<%dH" % u32(p, 8), self.take(u32(p, 8) * 2)))
        self.face_head = self.take(20)
        self.faces = [self.take(44) for _ in range(u16(self.face_head, 0))]
        self.moves = [self.take(u32(f, 36) * 16) for f in self.faces]
        if self.at != len(data):
            sys.exit("%d bytes at the end of the model are not understood" % (len(data) - self.at))

    def take(self, n):
        if self.at + n > len(self.data):
            sys.exit("the model is cut short")
        self.at += n
        return self.data[self.at - n:self.at]

    def write(self):
        out = [self.head, self.texture_head, *self.textures, self.material_head, *self.materials, self.bone_head, *self.bones,
               self.group_head, *self.groups, *self.group_lists, self.buffer_head, *self.buffers, *self.vertices, self.part_head, *self.parts]
        for i, p in zip(self.indices, self.palettes):
            out += [struct.pack("<%dH" % len(i), *i), struct.pack("<%dH" % len(p), *p)]
        return b"".join(out + [self.face_head, *self.faces, *self.moves])


def u16(b, at): return struct.unpack_from("<H", b, at)[0]
def u32(b, at): return struct.unpack_from("<I", b, at)[0]
def name_of(b): return b.split(b"\0")[0].decode("cp932", "replace")
def with_u32(b, at, v): return b[:at] + struct.pack("<I", v) + b[at + 4:]
def texture_of(material): return u16(material, 6)


# ---- textures, only to show them in the editor --------------------------------------------------------------

def gim(data):
    """A GIM picture as (width, height, RGBA), or None."""
    found = {}

    def blocks(at, end):
        while at + 16 <= end:
            kind, size, start = u16(data, at), u32(data, at + 4), u32(data, at + 12)
            if kind in (2, 3):
                blocks(at + start, min(end, at + size))
            elif kind in (4, 5):
                found[kind] = at + start
            if not size:
                return
            at += size

    def colour(kind, v):
        if kind == 3: return struct.pack("<I", v)
        if kind == 0: return bytes(((v & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v >> 11) * 255 // 31, 255))
        if kind == 1: return bytes(((v & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v >> 10 & 31) * 255 // 31, 255 * (v >> 15)))
        return bytes(((v & 15) * 17, (v >> 4 & 15) * 17, (v >> 8 & 15) * 17, (v >> 12) * 17))

    def rows(at):
        kind, order, w, h, bits, across, down = struct.unpack_from("<7H", data, at + 4)
        pitch, high = -(-(-(-w * bits // 8)) // across) * across, -(-h // down) * down
        raw = data[at + u32(data, at + 0x1C):][:pitch * high].ljust(pitch * high, b"\0")
        if order == 1:             # in blocks of 16 bytes by 8 rows
            flat, s = bytearray(pitch * high), 0
            for top in range(0, high, 8):
                for left in range(0, pitch, 16):
                    for r in range(8):
                        flat[(top + r) * pitch + left:(top + r) * pitch + left + 16] = raw[s:s + 16]
                        s += 16
            raw = bytes(flat)
        return kind, w, h, pitch, raw

    blocks(16, len(data))
    if 4 not in found:
        return None
    kind, w, h, pitch, raw = rows(found[4])
    colours = []
    if 5 in found:
        k, n, m, _, p = rows(found[5])
        size = 4 if k == 3 else 2
        colours = [colour(k, int.from_bytes(p[i * size:i * size + size], "little")) for i in range(n * m)]
    out = []
    for y in range(h):
        r = raw[y * pitch:(y + 1) * pitch]
        if kind == 5: out += [colours[v] for v in r[:w]]
        elif kind == 4: out += [colours[r[x >> 1] >> (x & 1) * 4 & 15] for x in range(w)]
        elif kind == 3: out.append(r[:w * 4])
        elif kind < 3: out += [colour(kind, u16(r, x * 2)) for x in range(w)]
        else: return None
    return w, h, b"".join(out)


def png(w, h, px):
    def chunk(kind, d): return struct.pack(">I", len(d)) + kind + d + struct.pack(">I", zlib.crc32(kind + d))
    rows = b"".join(b"\0" + px[y * w * 4:(y + 1) * w * 4] for y in range(h))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")


def picture_beside(model_path, name):
    """The game's file for a texture's name, whatever its case."""
    for folder in ("PSP", "psp", "."):
        d = os.path.join(os.path.dirname(model_path) or ".", folder)
        if os.path.isdir(d):
            for f in os.listdir(d):
                if f.lower() == os.path.splitext(name)[0].lower() + ".gim":
                    with open(os.path.join(d, f), "rb") as g:
                        return gim(g.read())
    return None


# ---- to glTF ---------------------------------------------------------------------------------------------------
# The game's space is the other way round in depth: z changes its sign, and triangles their order.

def export(model_path, out_path):
    with open(model_path, "rb") as f:
        m = Model(f.read())
    blob, views, accessors = bytearray(), [], []

    def view(data):
        while len(blob) % 4: blob.append(0)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
        blob.extend(data)
        return len(views) - 1

    def accessor(rows, kind, code, component, limits=False, normal=False):
        flat = [v for r in rows for v in r]
        a = {"bufferView": view(struct.pack("<%d%s" % (len(flat), code), *flat)), "componentType": component, "count": len(rows), "type": kind}
        if limits: a["min"], a["max"] = [min(c) for c in zip(*rows)], [max(c) for c in zip(*rows)]
        if normal: a["normalized"] = True
        accessors.append(a)
        return len(accessors) - 1

    places = []
    for b in m.bones:
        place = list(struct.unpack_from("<16f", b, 0x20))
        for k in (2, 6, 8, 9, 14): place[k] = -place[k]
        places.append(place)
    nodes, roots = [], []
    for i, b in enumerate(m.bones):
        parent = struct.unpack_from("<h", b, 0x74)[0]
        parent = parent if 0 <= parent < len(m.bones) and parent != i else -1
        place = times(inverted(places[parent]), places[i]) if parent >= 0 else places[i]
        turned = any(abs(place[k] - (k % 5 == 0)) > 1e-5 for k in range(12))
        nodes.append({"name": "%02d %s" % (i, name_of(b)), **({"matrix": place} if turned else {"translation": place[12:15]})})
        if parent >= 0: nodes[parent].setdefault("children", []).append(i)
        else: roots.append(i)
    inverse = accessor([inverted(p) for p in places], "MAT4", "f", 5126)

    images, textures, materials = [], [], []
    for t in m.textures:
        p = picture_beside(model_path, name_of(t))
        if p:
            images.append({"name": name_of(t), "mimeType": "image/png", "bufferView": view(png(*p))})
            textures.append({"source": len(images) - 1})
        else:
            textures.append(None)
    where = [i for i, t in enumerate(textures) if t]
    for i, k in enumerate(m.materials):
        t = texture_of(k)
        look = {"metallicFactor": 0, "roughnessFactor": 1}
        if t < len(textures) and textures[t]: look["baseColorTexture"] = {"index": where.index(t)}
        materials.append({"name": "%02d %s" % (i, name_of(m.textures[t]) if t < len(m.textures) else ""), "pbrMetallicRoughness": look, "alphaMode": "MASK", "doubleSided": True})

    # Offsets of the faces, by the number of a vertex.
    base = [u32(m.moves[0], i * 16) for i in range(len(m.moves[0]) // 16)] if m.faces else []
    offsets = []
    for moves in m.moves[1:]:
        offsets.append({base[i]: (x, y, -z) for i, x, y, z in struct.iter_unpack("<I3f", moves)})
    primitives = []
    for part, indices, palette in zip(m.parts, m.indices, m.palettes):
        rows = list(struct.iter_unpack("<3f3f2f4B4B4fI", m.vertices[u16(part, 0)]))
        joints, weights = [], []
        for r in rows:
            w = [max(0.0, v) for v in r[16:20]]
            if sum(w) <= 0: w = [1.0, 0, 0, 0]
            weights.append([v / sum(w) for v in w])
            joints.append([palette[r[12 + k]] if w[k] > 0 and r[12 + k] < len(palette) else 0 for k in range(4)])
        turned = [(indices[i], indices[i + 2], indices[i + 1]) for i in range(0, len(indices) - 2, 3)]
        lengths = [math.sqrt(sum(v * v for v in r[3:6])) or 1 for r in rows]
        p = {"attributes": {
                "POSITION": accessor([(r[0], r[1], -r[2]) for r in rows], "VEC3", "f", 5126, True),
                "NORMAL": accessor([(r[3] / l, r[4] / l, -r[5] / l) if any(r[3:6]) else (0, 1, 0) for r, l in zip(rows, lengths)], "VEC3", "f", 5126),
                "TEXCOORD_0": accessor([r[6:8] for r in rows], "VEC2", "f", 5126),
                "JOINTS_0": accessor(joints, "VEC4", "H", 5123),
                "WEIGHTS_0": accessor(weights, "VEC4", "f", 5126)},
             "indices": accessor([(v,) for t in turned for v in t], "SCALAR", "H", 5123), "material": u16(part, 12)}
        if any(r[8:12] != (255, 255, 255, 255) for r in rows):      # kept as blue, green, red
            p["attributes"]["COLOR_0"] = accessor([(r[10], r[9], r[8], r[11]) for r in rows], "VEC4", "B", 5121, normal=True)
        if offsets:
            p["targets"] = [{"POSITION": accessor([o.get(r[20], (0, 0, 0)) for r in rows], "VEC3", "f", 5126, True)} for o in offsets]
        primitives.append(p)
    mesh = {"name": "model", "primitives": primitives}
    if offsets:
        mesh["weights"] = [0] * len(offsets)
        mesh["extras"] = {"targetNames": ["%02d %s" % (i + 1, name_of(f[:32])) for i, f in enumerate(m.faces[1:])]}
    nodes.append({"name": "model", "mesh": 0, "skin": 0})
    g = {"asset": {"version": "2.0", "generator": "megpoid-recomp tools/model.py"}, "scene": 0, "scenes": [{"nodes": roots + [len(nodes) - 1]}],
         "nodes": nodes, "meshes": [mesh], "skins": [{"joints": list(range(len(m.bones))), "inverseBindMatrices": inverse}],
         "materials": materials, "accessors": accessors, "bufferViews": views}
    if images: g.update(images=images, textures=[t for t in textures if t])
    while len(blob) % 4: blob.append(0)
    g["buffers"] = [{"byteLength": len(blob)}]
    text = json.dumps(g, ensure_ascii=False).encode()
    text += b" " * (-len(text) % 4)
    with open(out_path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(blob)) + struct.pack("<I4s", len(text), b"JSON") + text + struct.pack("<I4s", len(blob), b"BIN\0") + blob)
    print("%s: %d triangles, %d bones, %d materials, %d faces" % (out_path, sum(len(i) for i in m.indices) // 3, len(m.bones), len(m.materials), max(0, len(m.faces) - 1)))


# ---- from glTF -------------------------------------------------------------------------------------------------

class Scene:
    CODES = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}
    WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
    MOST = {5120: 127, 5121: 255, 5122: 32767, 5123: 65535, 5125: 1, 5126: 1}

    def __init__(self, path):
        with open(path, "rb") as f:
            d = f.read()
        inside = None
        if d[:4] == b"glTF":
            size = u32(d, 12)
            self.g = json.loads(d[20:20 + size])
            inside = d[28 + size:]
        else:
            self.g = json.loads(d)
        self.buffers = []
        for b in self.g.get("buffers", []):
            uri = b.get("uri")
            if uri is None: self.buffers.append(inside)
            elif uri.startswith("data:"): self.buffers.append(base64.b64decode(uri.split(",", 1)[1]))
            else:
                with open(os.path.join(os.path.dirname(path), uri), "rb") as f:
                    self.buffers.append(f.read())

    def packed(self, view, offset, code, width, count):
        v = self.g["bufferViews"][view]
        row = struct.Struct("<%d%s" % (width, code))
        start, step = v.get("byteOffset", 0) + offset, v.get("byteStride") or row.size
        return [row.unpack_from(self.buffers[v["buffer"]], start + i * step) for i in range(count)]

    def rows(self, index):
        a = self.g["accessors"][index]
        code, width = self.CODES[a["componentType"]], self.WIDTH[a["type"]]
        rows = self.packed(a["bufferView"], a.get("byteOffset", 0), code, width, a["count"]) if "bufferView" in a else [(0,) * width] * a["count"]
        if "sparse" in a:
            s = a["sparse"]
            at = self.packed(s["indices"]["bufferView"], s["indices"].get("byteOffset", 0), self.CODES[s["indices"]["componentType"]], 1, s["count"])
            for (i,), r in zip(at, self.packed(s["values"]["bufferView"], s["values"].get("byteOffset", 0), code, width, s["count"])):
                rows[i] = r
        if a.get("normalized"):
            most = self.MOST[a["componentType"]]
            rows = [tuple(v / most for v in r) for r in rows]
        return rows


def matrix(n):
    if "matrix" in n: return n["matrix"]
    x, y, z, w = n.get("rotation", (0, 0, 0, 1))
    s, t = n.get("scale", (1, 1, 1)), n.get("translation", (0, 0, 0))
    r = (1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y))
    return [r[0] * s[0], r[1] * s[0], r[2] * s[0], 0, r[3] * s[1], r[4] * s[1], r[5] * s[1], 0, r[6] * s[2], r[7] * s[2], r[8] * s[2], 0, *t, 1]


def times(a, b): return [sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4)) for c in range(4) for r in range(4)]
def moved(m, p, w): return tuple(m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r] * w for r in range(3))


def inverted(m):
    """Of a matrix without perspective."""
    a, b, c = m[0:3], m[4:7], m[8:11]
    def cross(p, q): return [p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]]
    rows = cross(b, c), cross(c, a), cross(a, b)
    size = sum(p * q for p, q in zip(a, rows[0]))
    if abs(size) < 1e-12: return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    rows = [[v / size for v in r] for r in rows]
    t = [-sum(p * q for p, q in zip(r, m[12:15])) for r in rows]
    return [rows[r][k] if r < 3 else 0 for k in range(3) for r in range(4)] + t + [1]


def number(name, most, what):
    digits = name[:len(name) - len(name.lstrip("0123456789"))]
    if not digits or int(digits) >= most:
        sys.exit('%s "%s": its name must start with the number of one of the %d the game\'s model has' % (what, name, most))
    return int(digits)


def bring_in(model_path, scene_path, out_path):
    with open(model_path, "rb") as f:
        m = Model(f.read())
    before = len(m.data)
    s = Scene(scene_path)
    g = s.g
    names = [name_of(f[:32]) for f in m.faces[1:]]
    corners, vertices = {}, []         # vertices: position, normal, uv, colour, ((bone, weight)...), offsets of the faces
    triangles = [[] for _ in m.materials]

    def visit(index, above):
        n = g["nodes"][index]
        here = times(above, matrix(n))
        if "mesh" in n:
            skin = g["skins"][n["skin"]] if "skin" in n else None
            # A skinned mesh stands where its bones put it, and its node's own place does not count.
            add_mesh(g["meshes"][n["mesh"]], [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1] if skin else here, skin)
        for c in n.get("children", []): visit(c, here)

    def add_mesh(mesh, place, skin):
        bones = [number(g["nodes"][j].get("name", ""), len(m.bones), "bone") for j in skin["joints"]] if skin else None
        targets = mesh.get("extras", {}).get("targetNames", [])
        for p in mesh["primitives"]:
            if p.get("mode", 4) != 4: continue
            if "material" not in p: sys.exit("a part of the mesh has no material")
            material = number(g["materials"][p["material"]].get("name", ""), len(m.materials), "material")
            a = p["attributes"]
            positions = s.rows(a["POSITION"])
            count = len(positions)
            normals = s.rows(a["NORMAL"]) if "NORMAL" in a else [(0, 1, 0)] * count
            uvs = s.rows(a["TEXCOORD_0"]) if "TEXCOORD_0" in a else [(0, 0)] * count
            colours = s.rows(a["COLOR_0"]) if "COLOR_0" in a else [(1, 1, 1, 1)] * count
            joints = s.rows(a["JOINTS_0"]) if skin and "JOINTS_0" in a else [(0, 0, 0, 0)] * count
            weights = s.rows(a["WEIGHTS_0"]) if skin and "WEIGHTS_0" in a else [(1, 0, 0, 0)] * count
            faces = [None] * len(names)
            for i, t in enumerate(p.get("targets", [])):
                k = number(targets[i], len(names) + 1, "face") - 1 if i < len(targets) else i
                if 0 <= k < len(names) and "POSITION" in t: faces[k] = s.rows(t["POSITION"])
            numbers = []
            for i in range(count):
                x, y, z = moved(place, positions[i], 1)
                nx, ny, nz = moved(place, normals[i], 0)
                l = math.sqrt(nx * nx + ny * ny + nz * nz) or 1
                pull = {}
                for j, w in zip(joints[i], weights[i]):
                    if w > 1e-4:
                        b = bones[j] if bones else 0
                        pull[b] = pull.get(b, 0) + w
                pull = sorted(pull.items(), key=lambda e: -e[1])[:4] or [(0, 1.0)]
                whole = sum(w for _, w in pull)
                c = tuple(max(0, min(255, round(v * 255))) for v in tuple(colours[i])[:4])
                shift = tuple(None if f is None or not any(abs(v) > 1e-7 for v in f[i]) else moved(place, f[i], 0) for f in faces)
                v = ((x, y, -z), (nx / l, ny / l, -nz / l), tuple(uvs[i]), c if len(c) == 4 else c + (255,), tuple((b, w / whole) for b, w in pull), shift)
                if v not in corners:
                    corners[v] = len(vertices)
                    vertices.append(v)
                numbers.append(corners[v])
            order = [i for i, in s.rows(p["indices"])] if "indices" in p else range(count)
            order = [numbers[i] for i in order]
            triangles[material] += [(order[i], order[i + 2], order[i + 1]) for i in range(0, len(order) - 2, 3)]

    for r in g["scenes"][g.get("scene", 0)]["nodes"]: visit(r, matrix({}))
    if not vertices: sys.exit("there is no mesh in " + scene_path)

    # The game draws a part with one material and few bones; more bones make more parts, in the old order of materials.
    kind = u16(m.buffers[0], 0) if m.buffers else 0
    order = []
    for p in m.parts:
        if u16(p, 12) not in order: order.append(u16(p, 12))
    order += [i for i in range(len(m.materials)) if i not in order]
    m.buffers, m.vertices, m.parts, m.indices, m.palettes = [], [], [], [], []

    def finish(material, bones, local, indices):
        bones = sorted(bones)
        rows = []
        for v in local:
            p, n, uv, c, pull, _ = vertices[v]
            slots = [bones.index(b) for b, _ in pull] + [0] * (4 - len(pull))
            rows.append(struct.pack("<3f3f2f4B4B4fI", *p, *n, *uv, c[2], c[1], c[0], c[3], *slots, *([w for _, w in pull] + [0.0] * (4 - len(pull))), v))
        m.parts.append(struct.pack("<4H4I", len(m.buffers), 0, len(indices), 0, len(bones), material, 0, 0))
        m.buffers.append(struct.pack("<2H4I", kind, len(rows), 0, 0, 0, 0)[:20])
        m.vertices.append(b"".join(rows))
        m.indices.append(indices)
        m.palettes.append(bones)

    for material in order:
        left = triangles[material]
        while left:
            # With bone 0 always, as the game has it: it does not move a part that has one bone only.
            bones, local, indices, later = {0}, {}, [], []
            for t in left:
                more = bones | {b for v in t for b, _ in vertices[v][4]}
                if len(more) > BONES_AT_ONCE or len(local) + 3 > MOST_VERTICES or len(indices) + 3 > MOST_VERTICES:
                    later.append(t)
                    continue
                bones = more
                indices += [local.setdefault(v, len(local)) for v in t]
            finish(material, bones, local, indices)
            left = later
    m.buffer_head, m.part_head = with_u32(m.buffer_head, 0, len(m.buffers)), with_u32(m.part_head, 0, len(m.parts))

    if m.faces:
        moving = [i for i, v in enumerate(vertices) if any(v[5])]
        if not moving: moving = [0]    # the game expects one at least
        at = {v: i for i, v in enumerate(moving)}
        m.moves = [b"".join(struct.pack("<I3f", v, *vertices[v][0]) for v in moving)]
        for k in range(len(names)):
            rows = [struct.pack("<I3f", at[v], o[0], o[1], -o[2]) for v in moving for o in [vertices[v][5][k]] if o]
            m.moves.append(b"".join(rows) or struct.pack("<I3f", 0, 0, 0, 0))
        m.faces = [with_u32(f, 36, len(r) // 16) for f, r in zip(m.faces, m.moves)]
    data = m.write()
    Model(data)
    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(data)
    print("%s: %d triangles in %d parts, %d vertices, %d KB (the game's own: %d KB)" % (out_path, sum(len(i) for i in m.indices) // 3, len(m.parts), len(vertices), len(data) // 1024, before // 1024))
    if len(data) > before * 1.5 + 100000:
        print("warning: the game may not have the memory for a model so much larger than its own")


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "export": export(sys.argv[2], sys.argv[3])
    elif len(sys.argv) == 5 and sys.argv[1] == "import": bring_in(sys.argv[2], sys.argv[3], sys.argv[4])
    else: sys.exit(__doc__)
