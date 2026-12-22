"""Print a decrypted PSP module's sections and imports, marking what psprecomp lacks.

    python3 -I tools/elf_info.py <elf>
"""
import collections
import pathlib
import re
import struct
import sys

d = pathlib.Path(sys.argv[1]).read_bytes()
root = pathlib.Path(__file__).resolve().parent.parent
known = {}
for f in [*root.glob("third_party/psprecomp/src/**/*.c"), *root.glob("src/**/*.c")]:
    for nid, lib, name in re.findall(r'psp_hle_register(?:_unnamed)?\(\s*0x([0-9A-Fa-f]{8}),\s*"(\w+)"(?:,\s*"(\w+)")?', f.read_text()):
        known[int(nid, 16)] = name or "(unnamed)"

shoff, = struct.unpack_from("<I", d, 32)
shent, shnum, shstr = struct.unpack_from("<3H", d, 46)
secs = [struct.unpack_from("<10I", d, shoff + i * shent) for i in range(shnum)]
stab = secs[shstr][4] if shnum else 0


def cstr(o):
    return d[o:d.index(b"\0", o)].decode("latin1")


print("sections")
for s in secs:
    print(f"  {s[3]:08X} +{s[5]:<8X} off {s[4]:08X} type {s[1]:<10X} flags {s[2]:X}  {cstr(stab + s[0])}")

phoff, = struct.unpack_from("<I", d, 28)
off, vaddr, paddr = struct.unpack_from("<3I", d, phoff + 4)
bias = off - vaddr
top, end = struct.unpack_from("<2I", d, (paddr & 0x7FFFFFFF) + 0x2C)
missing = collections.OrderedDict()
print("imports")
e = top
while e < end:
    name, ver, attr, words, nvar, nfn, nids, stubs = struct.unpack_from("<IHHBBHII", d, e + bias)
    lib = cstr(name + bias) if name else "?"
    print(f"  {lib}  {nfn} functions, stubs at {stubs:08X}")
    for i in range(nfn):
        nid, = struct.unpack_from("<I", d, nids + bias + i * 4)
        if nid not in known:
            missing.setdefault(lib, []).append((nid, stubs + i * 8))
    e += words * 4
print("missing from the runtime:", sum(map(len, missing.values())))
for lib, l in missing.items():
    print(f"  {lib}: " + " ".join(f"{n:08X}@{a:X}" for n, a in l))
