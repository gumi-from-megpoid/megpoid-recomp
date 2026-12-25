#!/usr/bin/env python3
"""no_traces.py <file or folder>...: fails if anything in it names whoever built it: the user of this computer, their home
folder, their full name or the computer's own name. File names, plain text and Windows' two-byte text are looked at, in any case.
What is packed has to be looked at before it is packed."""
import getpass
import os
import pwd
import re
import socket
import sys
from pathlib import Path


def names():
    user = getpass.getuser()
    found = {user, str(Path.home()), pwd.getpwuid(os.getuid()).pw_gecos.split(",")[0].strip(), socket.gethostname().removesuffix(".local")}
    # Short or common words would be found everywhere.
    return {n for n in found if len(n) >= 5 and n.lower() not in ("admin", "build", "builder", "localhost", "runner", "ubuntu")}


def main():
    words = names()
    look = re.compile(b"|".join(re.escape(n.encode(e)) for n in sorted(words) for e in ("utf-8", "utf-16-le")), re.I)
    files = bad = 0
    for top in map(Path, sys.argv[1:]):
        for path in [top, *top.rglob("*")] if top.is_dir() else [top]:
            inside = path.relative_to(top).as_posix() if path != top else path.name
            target = os.readlink(path) if path.is_symlink() else ""
            if look.search((inside + "\n" + target).encode()):
                print("named after the builder:", inside)
                bad += 1
            if path.is_symlink() or not path.is_file():
                continue
            files += 1
            if look.search(path.read_bytes()):
                print("names the builder:", inside)
                bad += 1
    if not words or not files:
        sys.exit("no_traces.py: nothing to look for, or nothing to look at")
    print(f"{files} files looked through" + (f": {bad} name the builder" if bad else ": none names the builder"))
    sys.exit(bool(bad))


if __name__ == "__main__":
    main()
