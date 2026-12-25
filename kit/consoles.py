"""The game for the 3DS and the PS2, made of the player's own files: called by make.py.

All of the program but what is made of the game comes compiled (tools/kit_consoles.sh). Here the game's code is translated,
assembled and linked to it, and the songs and the movie are converted to what a console can play.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

import __main__ as kit
from __main__ import EXE, KIT, Failed, progress, run

NAME = "Megpoid the Music#"
TITLES = {"3ds": f"{NAME} (3DS)", "ps2": f"{NAME} (PS2)"}
TOOLS, INCLUDE = KIT / "tools", KIT / "include"
ROOM = 1100 << 20


def python(tool, *arguments):
    run(sys.executable, "-I", "-B", TOOLS / tool, *arguments)


def files(what, *arguments, start=None, end=None):
    """The program that converts. It says how far it is as make.py does."""
    if start is None:
        return run(TOOLS / ("files" + EXE), what, *arguments, env={**os.environ, "MEGPOID_RESOURCES": str(KIT.parent)})
    last = []
    with kit.lock:
        if kit.stopping.is_set():
            raise Failed("stopped")
        p = subprocess.Popen([str(TOOLS / ("files" + EXE)), what, *map(str, arguments)], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True, errors="replace", **kit.QUIET)
        kit.running.add(p)
    for line in p.stdout:
        if line.startswith("= "):
            progress(start + (end - start) * float(line[2:]))
        else:
            last = [*last[-20:], line]
    code = p.wait()
    with kit.lock:
        kit.running.discard(p)
    if code:
        raise Failed(f"files {what}: {code}\n" + "".join(last))


def disc(source, to, work, start, end):
    """What a console reads of the disc: all but what came converted."""
    usrdir = to / "PSP_GAME" / "USRDIR"
    for path in sorted(source.rglob("*")):
        name = path.relative_to(source).as_posix()
        if not path.is_file() or path.name == ".DS_Store" or path.name.startswith("STATIC.") or path.name == "OPENING.PMF":
            continue
        if name in ("UMD_DATA.BIN", "PSP_GAME/PARAM.SFO", "PSP_GAME/ICON0.PNG") or name.startswith("PSP_GAME/USRDIR/"):
            (to / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, to / name)
            if kit.stopping.is_set():
                raise Failed("stopped")
    files("convert", source / "PSP_GAME" / "USRDIR", work / "usrdir", start=start, end=end)
    (usrdir / "MOVIES" / "PSP").mkdir(parents=True, exist_ok=True)
    for name, place in (("STATIC.ZIP", ""), ("STATIC.IDX", ""), ("OPENING.PMF", "MOVIES/PSP")):
        shutil.move(work / "usrdir" / name, usrdir / place / name)


def objects(folder):
    return sorted((folder / "obj").glob("*.o"))


def n3ds(game, out, work):
    k, env = KIT / "3ds", kit.compiler_env(work)
    kit.emit(game / "prepared.elf", work / "c")
    python("to_arm.py", game / "prepared.elf", work / "arm", work / "c")
    progress(0.05)
    files("pictures", game / "disc" / "PSP_GAME" / "USRDIR", work / "arm" / "pictures.s")
    progress(0.06)
    arm = ["-target", "armv6k-none-eabihf", "-mcpu=mpcore", "-mfloat-abi=hard"]
    run(kit.zig(), "clang", *arm, "-c", "game.s", "-o", "game.o", cwd=work / "arm", env=env)
    run(kit.zig(), "clang", *arm, "-c", "pictures.s", "-o", "pictures.o", cwd=work / "arm", env=env)
    run(kit.zig(), "clang", *arm, "-O2", "-w", "-mtp=soft", "-ffunction-sections", "-fomit-frame-pointer", "-fwrapv", "-fno-strict-aliasing", "-D__3DS__",
        "-DPSPRECOMP_REAL_THREADS=1", "-nostdlibinc", "-I", INCLUDE, "-I", work / "arm", "-c", INCLUDE / "vfpu_ops.c", "-o", work / "arm" / "vfpu_ops.o", env=env)
    lib = k / "lib"
    run(kit.zig(), "ld.lld", "-T", k / "3dsx.ld", "-d", "--emit-relocs", "--gc-sections", "--defsym=__sync_synchronize=__sync_synchronize_dmb",
        "-o", work / "megpoid.elf", *(lib / n for n in ("3dsx_crt0.o", "crti.o", "crtbegin.o")), *objects(k), work / "arm" / "game.o", work / "arm" / "pictures.o", work / "arm" / "vfpu_ops.o",
        "-L", lib, "-lcitro3d", "-lctru", "-lm", "--start-group", "-lgcc", "-lc", "-lsysbase", "--end-group", lib / "crtend.o", lib / "crtn.o", env=env)
    progress(0.1)
    card = out / "3ds" / NAME
    (card / "data").mkdir(parents=True)
    python("to_3dsx.py", work / "megpoid.elf", k / "megpoid.smdh", card / f"{NAME}.3dsx")
    shutil.copyfile(k / "README.txt", out / "README.txt")
    disc(game / "disc", card / "disc", work, 0.1, 0.99)


def at_sixteens(elf):
    """The PS2 loads a part of a program only to where the address divides by 16."""
    data = elf.read_bytes()
    at, size, count = struct.unpack_from("<I", data, 28)[0], *struct.unpack_from("<HH", data, 42)
    return all(kind != 1 or not (offset | address) & 15 for kind, offset, address in (struct.unpack_from("<III", data, at + size * i) for i in range(count)))


def ps2(game, out, work):
    k, ee = KIT / "ps2", work / "ee"
    tool = lambda name: k / "bin" / (name + EXE)
    env = {**os.environ, **({"LD_LIBRARY_PATH": str(k / "bin")} if sys.platform.startswith("linux") else {})}
    kit.emit(game / "prepared.elf", work / "c")
    python("to_ee.py", game / "prepared.elf", game / "EBOOT.elf", ee, work / "c")
    progress(0.06)
    files("pictures", game / "disc" / "PSP_GAME" / "USRDIR", ee / "pictures.s")
    kind = ["-march=r5900", "-mhard-float", "-msingle-float"]
    run(tool("cc1"), "-quiet", "-isystem", INCLUDE, "-I", ee, "-D", "_EE", "-D", "PSPRECOMP_REAL_THREADS=1", INCLUDE / "vfpu_ops.c", "-G", "0", *kind, "-mno-llsc", "-mno-shared", "-mplt",
        "-O2", "-w", "-ffunction-sections", "-fdata-sections", "-o", ee / "vfpu_ops.s", env=env)
    for name in ("game", "pictures", "vfpu_ops"):
        run(tool("as"), "-G", "0", "-EL", "-O2", "-mabi=n32", "-mno-shared", "-call_nonpic", *kind, "-o", f"{name}.o", f"{name}.s", cwd=ee, env=env)
    lib = k / "lib"
    end = ["-laudsrv", "-lfileXio", "-lpad", "-lmc", "-lcdvd", "-lpatches", "-lm", "-lcglue", "-lkernel", "-lgcc", "-lm",
           "--start-group", "-lc", "-lcdvd", "-lpthread", "-lpthreadglue", "-lcglue", "-lkernel", "--end-group", "-lgcc"]
    usb = out / "usb" / NAME
    usb.mkdir(parents=True)
    elf = work / "megpoid.elf"
    run(tool("ld"), "-EL", "-G", "0", "-s", "-T", k / "linkfile", "--gc-sections", "--wrap=stat", "--wrap=rename", "--wrap=_fstat", "--wrap=__smakebuf_r", "-zmax-page-size=128",
        "-o", elf, *(lib / n for n in ("crt0.o", "crti.o", "crtbegin.o")), *sorted([*objects(k), ee / "vfpu_ops.o", ee / "pictures.o"], key=lambda p: p.name), ee / "game.o",
        "-L", lib, *end, lib / "crtend.o", lib / "crtn.o", env=env)
    if not at_sixteens(elf):
        raise Failed("a part of the program is not at a multiple of 16")
    shutil.copyfile(elf, usb / f"{NAME}.elf")
    shutil.copyfile(k / "README.txt", out / "README.txt")
    progress(0.1)
    disc(game / "disc", usb / "disc", work, 0.1, 0.93)
    system = work / "SYSTEM.CNF"
    system.write_bytes(b"BOOT2 = cdrom0:\\MEGP_390.10;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n")
    python("iso.py", f"MEGP_390.10={elf}", f"SYSTEM.CNF={system}", f"PSP_GAME={usb / 'disc' / 'PSP_GAME'}", f"UMD_DATA.BIN={usb / 'disc' / 'UMD_DATA.BIN'}", out / f"{NAME}.iso", "MEGPOID")


def make(what, game, to):
    to.mkdir(parents=True, exist_ok=True)
    if shutil.disk_usage(to).free < ROOM * (2 if what == "ps2" else 1):
        raise Failed(f"there is not enough free space in {to}")
    progress(0.01)
    with tempfile.TemporaryDirectory(prefix=".megpoid-", dir=to, ignore_cleanup_errors=True) as work:
        work = Path(work)
        out = work / "out"
        out.mkdir()
        {"3ds": n3ds, "ps2": ps2}[what](game, out, work)
        if kit.stopping.is_set():
            raise Failed("stopped")
        # What was made before stays: there may be saves in it.
        place, number = to / TITLES[what], 1
        while place.exists():
            number += 1
            place = to / f"{TITLES[what]} {number}"
        os.rename(out, place)
    print(f"made: {place}", flush=True)
    progress(1)
