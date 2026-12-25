#!/usr/bin/env python3
"""audio_first.py <audsrv.irx> <out>: the second processor's sound server with threads that go before the file server's.
As it is they rank the same (40), and while a disc looks for a place, a tenth of a second, no sound is taken."""
import struct, sys
d = bytearray(open(sys.argv[1], "rb").read())
for was, now in ((0x24050027, 0x24050017), (0x24050028, 0x24050018)):       # li a1, 39 and 40: the priority of a new thread
    at = [i for i in range(0, len(d) - 3, 4) if struct.unpack_from("<I", d, i)[0] == was]
    if len(at) != 1: sys.exit("audio_first.py: this is another audsrv.irx")
    struct.pack_into("<I", d, at[0], now)
open(sys.argv[2], "wb").write(d)
