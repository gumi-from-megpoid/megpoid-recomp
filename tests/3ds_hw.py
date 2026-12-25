#!/usr/bin/env python3
"""The 3DS version on a real console, over the network.

    3ds_hw.py find                              consoles that wait: in the Homebrew Launcher (press Y there), or with the link program
    3ds_hw.py start <address>                   from the Homebrew Launcher: puts the link program on the console and starts it
    3ds_hw.py run <address> <name> [<seconds>:<button or shot>...]     a test build (HW=1 tools/3ds.sh); as with tests/3ds.sh, and it has to end with quit
    3ds_hw.py get|put|list <address> <path on the card> [<file here>]

A test has a folder of its own on the card, /3ds/Megpoid the Music#/test, so it leaves the player's saves alone. What comes back goes to
build/test/3dshw/<name>. SAVE: a folder with PSP/ in it for its Memory Stick. LANGUAGE=english or japanese. ALL=1: every song is open, nobody fails, and notes are hit."""
import os, socket, struct, subprocess, sys, time, zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HERE = "/3ds/Megpoid the Music#"
AGENT = ROOT / "build/console/3ds/megpoid-link.3dsx"
BUTTON = dict(start=8, select=1, circle=0x2000, cross=0x4000, triangle=0x1000, square=0x8000, up=0x10, down=0x40, left=0x80, right=0x20, l=0x100, r=0x200)


def read(s, n):
    b = b""
    while len(b) < n:
        k = s.recv(n - len(b))
        if not k: raise ConnectionError("the console hung up")
        b += k
    return b


def ask(to, what, path="", data=b"", seconds=60):
    with socket.create_connection((to, 17492), 5) as s:
        s.settimeout(seconds)
        p = path.encode()
        s.sendall(what.encode().ljust(4) + struct.pack("<I", len(p)) + p + struct.pack("<I", len(data)) + data)
        bad, n = struct.unpack("<II", read(s, 8))
        b = read(s, n)
        if bad: raise RuntimeError(f"{what} {path}: error {bad:#x}")
        return b


def linked(to):
    try: return ask(to, "PING", seconds=5).decode()
    except (OSError, RuntimeError): return None


def find():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    s.bind(("", 17491))
    s.settimeout(0.5)
    found = set()
    for _ in range(6):
        s.sendto(b"3dsboot", ("255.255.255.255", 17491))
        try:
            while 1:
                b, a = s.recvfrom(64)
                if b.startswith(b"boot3ds"): found.add(a[0])
        except TimeoutError: pass
    for a in found: print(a, "waits in the Homebrew Launcher")
    return found


def launch(to, file):
    """The Homebrew Launcher's own way to get a program (3dslink's)."""
    data, name = file.read_bytes(), file.name.encode()
    with socket.create_connection((to, 17491), 5) as s:
        s.settimeout(60)
        s.sendall(struct.pack("<I", len(name)) + name + struct.pack("<I", len(data)))
        if struct.unpack("<i", read(s, 4))[0]: raise RuntimeError("the console does not take it")
        z = zlib.compressobj()
        packed = z.compress(data) + z.flush()
        for i in range(0, len(packed), 16384):
            k = packed[i:i + 16384]
            s.sendall(struct.pack("<I", len(k)) + k)
        if struct.unpack("<i", read(s, 4))[0]: raise RuntimeError("the console could not save it")
        arg = b"sdmc:/3ds/" + name + b"\0"
        s.sendall(struct.pack("<I", len(arg)) + arg)


def run(to, name, steps):
    out = ROOT / "build/test/3dshw" / name
    out.mkdir(parents=True, exist_ok=True)
    for f in out.glob("*"): f.unlink()
    lines, last = [], 0
    for s in steps:
        at, b = s.split(":", 1)
        last = max(last, float(at))
        if b.startswith("touch"): x, y = map(int, b[5:].split(",")); v = 1 << 28 | x << 12 | y
        elif b.startswith("slider"): v = 3 << 28 | int(b[6:])
        elif b.startswith("fine"): v = 2 << 28 | int(b[4:])
        else: v = 0xFFFFFFFF if b == "shot" else 0x40000000 if b == "quit" else int(b[1:], 16) if b[0] == "x" else BUTTON[b]
        lines.append(f"{at} {v:X}")
    if not steps or not steps[-1].endswith(":quit"): sys.exit("a test has to end with <seconds>:quit")
    if not linked(to): sys.exit("the link program does not answer there")
    try: (ROOT / "build/test/3dshw/last.txt").write_bytes(ask(to, "GET", HERE + "/test/log.txt"))      # of the run before, which may not have come back
    except (OSError, RuntimeError): pass
    for f in ask(to, "LIST", HERE + "/test").decode().split("\n") if "test/" in ask(to, "LIST", HERE).decode().split("\n") else []:
        if f and not f.endswith("/"): ask(to, "DEL", f"{HERE}/test/{f}")
    ask(to, "PUT", HERE + "/test/script.txt", ("\n".join(lines) + "\n").encode())
    if os.environ.get("LANGUAGE"): ask(to, "PUT", f"{HERE}/test/{os.environ['LANGUAGE']}")
    if os.environ.get("ALL"): ask(to, "PUT", HERE + "/test/all")
    if os.environ.get("SAVE"):
        base = Path(os.environ["SAVE"])
        for f in (base / "PSP").rglob("*"):
            if f.is_file(): ask(to, "PUT", f"{HERE}/test/data/ms/{f.relative_to(base)}", f.read_bytes())
    program = Path(os.environ.get("BIN", ROOT / "build/console/3ds/megpoid-hw.3dsx"))
    ask(to, "PUT", "/3ds/megpoid-test.3dsx", program.read_bytes(), 300)
    ask(to, "RUN", "/3ds/megpoid-test.3dsx")
    print(f"{name}: started; back in about {last + 15:.0f} s", flush=True)
    end = time.time() + last + 90
    time.sleep(last)
    while not linked(to):
        if time.time() > end: sys.exit(f"{name}: the console did not come back. What does its screen show?")
        time.sleep(2)
    for f in ask(to, "LIST", HERE + "/test").decode().split("\n"):
        if f in ("log.txt", "profile.bin") or f.startswith("shot"): (out / f).write_bytes(ask(to, "GET", f"{HERE}/test/{f}", seconds=120))
    print("".join(open(out / "log.txt", errors="replace").readlines()[-int(os.environ.get("LOG", 12)):]), end="")
    shots = sorted(map(str, out.glob("shot*.bin")))
    if shots: subprocess.run([ROOT / "build/venv/bin/python3", ROOT / "console/tools/sheet.py", out / "sheet.png", os.environ.get("COLS", "4"), os.environ.get("STEP", "1"), *shots])


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["find"]: find()
    elif a[:1] == ["start"]:
        launch(a[1], AGENT)
        for _ in range(20):
            time.sleep(1)
            if (w := linked(a[1])): print("linked:", w); break
        else: sys.exit("it does not answer")
    elif a[:1] == ["run"]: run(a[1], a[2], a[3:])
    elif a[:1] == ["get"]: Path(a[3]).write_bytes(ask(a[1], "GET", a[2], seconds=300))
    elif a[:1] == ["put"]: ask(a[1], "PUT", a[2], Path(a[3]).read_bytes(), 300)
    elif a[:1] == ["list"]: print(ask(a[1], "LIST", a[2]).decode(), end="")
    else: sys.exit(__doc__)
