"""An empty, formatted PS2 memory card for the emulator PCSX2, as a folder of ordinary files:  card.py <folder.ps2>
   PCSX2 makes the rest of the card of the files that are in it; only the card's first block has to be there."""
import os, struct, sys

b = b"Sony PS2 Memory Card Format " + b"1.2.0.0".ljust(12, b"\0")
b += struct.pack("<4H6I8x", 512, 2, 16, 0xFF00, 8192, 41, 8135, 0, 1023, 1022)      # sizes of a page, a cluster, a block; the clusters
b += struct.pack("<32I", 8, *[0] * 31) + b"\xff" * 128 + bytes((2, 0x2B))            # where the table of tables is; no bad blocks; its kind
os.makedirs(sys.argv[1], exist_ok=True)
with open(sys.argv[1] + "/_pcsx2_superblock", "wb") as f: f.write(b.ljust(8192, b"\xff"))
