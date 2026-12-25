#!/usr/bin/env python3
"""The firmware functions the game asks for: imports.py <prepared elf>, one "address nid library name" a line; or imports.py --names, all of the names.
The names are those psprecomp gives them."""
import glob, os, re, struct, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def names():
    all = {}
    listed = os.path.join(os.path.dirname(os.path.abspath(__file__)), "names.txt")      # in a player's kit, where the sources are not
    if os.path.exists(listed):
        return {int(l.split()[0], 16): l.split()[1] for l in open(listed)}
    for f in glob.glob(ROOT + "/third_party/psprecomp/src/**/*.c", recursive=True) + glob.glob(ROOT + "/src/host/*.c"):
        for m in re.finditer(r'(0x[0-9A-Fa-f]{8})u?\s*,\s*"(\w+)"\s*,\s*"(\w+)"', open(f, errors="ignore").read()):
            all[int(m[1], 16)] = m[3]
    return all

def imports(path):
    d = open(path, "rb").read()
    fo, va = struct.unpack_from("<II", d, 56)
    at = lambda a: a - va + fo
    pa, = struct.unpack_from("<I", d, 52 + 12)          # where the module's description is, by the loader's rule
    info = next(s for s in range(0x8c404e0, 0x8c404e4, 4))
    a, e = struct.unpack_from("<II", d, at(info) + 44)
    known, out = names(), []
    while a < e:
        name, _, size, _, nf, nids, stubs = struct.unpack_from("<IIBBHII", d, at(a))
        lib = d[at(name):].split(b"\0", 1)[0].decode()
        for i in range(nf):
            nid, = struct.unpack_from("<I", d, at(nids) + 4 * i)
            out.append((stubs + 8 * i, nid, lib, known.get(nid, "%s_%08X" % (lib, nid))))
        a += size * 4
    return out

def table(stubs):
    """The list of them that console/rt/kernel.c reads, in assembly for either console: by address, as the stubs are numbered."""
    of = [name for a, (nid, name) in sorted(stubs.items())]
    return ("\t.section .rodata\n\t.balign 4\n\t.globl game_imports, game_import_count\ngame_import_count: .word %d\ngame_imports:\n" % len(of)
            + "".join("\t.word 0x%08X, import_%d\n" % (nid, n) for n, (a, (nid, name)) in enumerate(sorted(stubs.items())))
            + "".join('import_%d: .asciz "%s"\n' % (n, name) for n, name in enumerate(of)) + "\t.balign 8\n")

if __name__ == "__main__":
    if sys.argv[1] == "--names":
        for nid, name in sorted(names().items()): print("%08X %s" % (nid, name))
    else:
        for a, n, l, f in sorted(imports(sys.argv[1])): print("%08X %08X %s %s" % (a, n, l, f))
