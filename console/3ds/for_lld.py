#!/usr/bin/env python3
"""devkitARM's 3dsx.ld as LLVM's linker takes it, for the players' kits: for_lld.py <3dsx.ld> <out>"""
import sys
from pathlib import Path

text = Path(sys.argv[1]).read_text()
for was, now in (
        # it asks for a segment of its own for what each thread has; console/tools/to_3dsx.py leaves that out again
        ("\tdata   PT_LOAD FLAGS(6) /* Read | Write */;\n", "\tdata   PT_LOAD FLAGS(6) /* Read | Write */;\n\ttls    PT_TLS;\n"),
        ("\t\t__tdata_lma_end = .;\n\t} : data\n", "\t\t__tdata_lma_end = .;\n\t} : data : tls\n"),
        ("\t\t*(.tcommon)\n\t\t. = ALIGN(4);\n\t} : data\n", "\t\t*(.tcommon)\n\t\t. = ALIGN(4);\n\t} : data : tls\n"),
        # it takes an alignment that is given as it is, also where a part needs more
        ("\t__bss_start__ = .;\n", "\t. = ALIGN(64);\n\t__bss_start__ = .;\n")):
    assert text.count(was) == 1, was
    text = text.replace(was, now)
Path(sys.argv[2]).write_text(text)
