#!/usr/bin/env python3
"""Every model through glTF and back: the triangles, with their weights and faces, must be the same.

    model_test.py <folder with BMD files> [part/parts]
"""
import collections, contextlib, glob, io, os, struct, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import model


def shape(path):
    """The triangles as a bag, rounded to where 32-bit floats survive the trip."""
    with open(path, "rb") as f:
        data = f.read()
    m = model.Model(data)
    assert m.write() == data, "not written back as it was read"
    base = [model.u32(m.moves[0], i * 16) for i in range(len(m.moves[0]) // 16)] if m.faces else []
    offsets = [{base[i]: v for i, *v in struct.iter_unpack("<I3f", r)} for r in m.moves[1:]]
    bag = collections.Counter()
    for p, indices, palette in zip(m.parts, m.indices, m.palettes):
        rows = []
        for r in struct.iter_unpack("<3f3f2f4B4B4fI", m.vertices[model.u16(p, 0)]):
            pull = collections.Counter()
            for slot, w in zip(r[12:16], r[16:20]):
                if w > 1e-4: pull[palette[slot]] += w
            pull = pull or {0: 1}
            whole = sum(pull.values())
            faces = tuple((k, tuple(round(v, 3) + 0.0 for v in o[r[20]])) for k, o in enumerate(offsets) if any(abs(v) > 1e-3 for v in o.get(r[20], ())))
            rows.append((tuple(round(v, 2) + 0.0 for v in r[:3] + r[6:8]), r[8:12], tuple(sorted((b, round(w / whole, 2)) for b, w in pull.items() if w / whole > 0.006)), faces))
        for i in range(0, len(indices) - 2, 3):
            bag[model.u16(p, 12), rows[indices[i]], rows[indices[i + 1]], rows[indices[i + 2]]] += 1
    return bag


files = sorted(glob.glob(os.path.join(sys.argv[1], "**", "*.BMD"), recursive=True))
part, parts = (int(v) for v in (sys.argv[2] if len(sys.argv) > 2 else "0/1").split("/"))
bad = 0
files = files[part::parts]
with tempfile.TemporaryDirectory() as d:
    for f in files:
        glb, back = os.path.join(d, "a.glb"), os.path.join(d, "a.bmd")
        with contextlib.redirect_stdout(io.StringIO()):
            model.export(f, glb)
            model.bring_in(f, glb, back)
        with open(back, "rb") as g:
            assert all(0 in p for p in model.Model(g.read()).palettes), "a part without bone 0, which the game may not move"
        a, b = shape(f), shape(back)
        # Rounding puts a few on the other side of a step.
        if sum(a.values()) != sum(b.values()) or sum((a - b).values()) > sum(a.values()) * 0.02:
            bad += 1
            print("%s: %d of %d triangles differ" % (f, sum((a - b).values()), sum(a.values())))
print("%d models, %d differ" % (len(files), bad))
sys.exit(bad > 0)
