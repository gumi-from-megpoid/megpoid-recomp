#!/usr/bin/env python3
"""Makes the game out of the prepared program (src/setup), on the player's own computer.

    make.py pc  <prepared elf> <library to write>
    make.py 3ds <game folder> <folder to write to>
    make.py ps2 <game folder> <folder to write to>

With --with-host after that it stops when its input ends: the program that asked for it is gone, or wants it to stop.

It stands in a folder that tools/kit.sh put together, with a compiler. A line "= <0 to 1>" on its output says how
far it is. What it makes comes from the game: it is the player's alone. The last two are in consoles.py.
"""
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

KIT = Path(__file__).resolve().parent
EXE = ".exe" if os.name == "nt" else ""
QUIET = {"creationflags": 0x08000000} if os.name == "nt" else {}       # no window of a console for each compiler


class Failed(Exception):
    pass


def progress(part):
    print(f"= {part:.3f}", flush=True)


running, lock, stopping = set(), threading.Lock(), threading.Event()


def run(*command, **more):
    with lock:
        if stopping.is_set():
            raise Failed("stopped")
        p = subprocess.Popen([str(c) for c in command], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **QUIET, **more)
        running.add(p)
    said = p.communicate()[0]
    with lock:
        running.discard(p)
    if p.returncode:
        raise Failed(f"{Path(str(command[0])).name} {command[1] if len(command) > 1 else ''}: {p.returncode}\n" + said.decode(errors="replace")[-3000:])
    return said


def stop_with_host():
    while os.read(0, 256):
        pass
    with lock:
        stopping.set()
        for p in running:
            p.kill()


def all_of(jobs, start, end):
    """Runs functions on all of the processor. Memory is what a small computer runs out of first: at most 16."""
    done = 0
    with ThreadPoolExecutor(min(os.cpu_count() or 2, 16)) as pool:
        waiting = [pool.submit(j) for j in jobs]
        try:
            for w in waiting:
                w.result()
                done += 1
                progress(start + (end - start) * done / len(waiting))
        except BaseException:
            pool.shutdown(cancel_futures=True)
            raise


def zig():
    return KIT / "zig" / ("zig" + EXE)


def machine():
    """The processor the game's program is for, which on Windows need not be the computer's own."""
    said = KIT / "system.txt"
    return said.read_text().strip() if said.exists() else {
        "arm64": "arm64", "aarch64": "arm64", "x86_64": "x64", "amd64": "x64"}.get(platform.machine().lower(), "x86")


def compiler_env(work):
    """Zig keeps what it makes for itself in these."""
    return {**os.environ, "ZIG_LOCAL_CACHE_DIR": str(work / "cache"), "ZIG_GLOBAL_CACHE_DIR": str(work / "cache")}


def emit(elf, folder):
    folder.mkdir()
    run(KIT / "tools" / ("recompile" + EXE), "emit", elf, folder, "megpoid")
    run(sys.executable, "-I", KIT / "tools" / "fix_generated.py", elf, folder)


def pc(elf, to):
    arch = {"arm64": "aarch64", "x64": "x86_64", "x86": "x86"}[machine()]
    clang = {"arm64": "aarch64", "x64": "x86_64", "x86": "i686"}[machine()]
    system = {"darwin": "mac", "win32": "windows"}.get(sys.platform, "linux")
    for left in to.parent.glob(".work-*"):         # of a time this was cut short
        shutil.rmtree(left, ignore_errors=True)
    with tempfile.TemporaryDirectory(prefix=".work-", dir=to.parent, ignore_cleanup_errors=True) as work:
        work = Path(work)
        env = compiler_env(work)
        progress(0.01)
        emit(elf, work / "c")
        progress(0.05)
        flags = ["-O2", "-w", "-fwrapv", "-fno-strict-aliasing", "-fno-stack-protector", "-DPSPRECOMP_FAST_MEMORY", "-nostdlibinc",
                 "-isystem", KIT / "c", "-isystem", KIT / "zig" / "lib" / "include", "-I", KIT / "psprecomp", "-I", KIT / "host", "-I", work / "c"]
        if system == "mac":
            flags += ["-target", f"{'arm64' if clang == 'aarch64' else clang}-apple-macos14.0"]
        elif system == "windows":
            flags += ["-target", f"{clang}-w64-windows-gnu", "-mno-stack-arg-probe"]
        else:
            flags += ["-target", f"{clang}-linux-gnu", "-fPIC"]
        if clang == "i686":
            flags += ["-msse2", "-mfpmath=sse"]
        kit = (KIT / "kit.txt").read_text().strip()
        jobs, objects = [], []
        for source in [*sorted((work / "c").glob("*.c")), KIT / "c" / "alone.c"]:
            o = work / (source.stem + ".o")
            objects.append(o)
            own = ["-O0"] if source.stem == "megpoid_register" else [f'-DMEGPOID_KIT="{kit}"'] if source.stem == "alone" else []
            jobs.append(lambda s=source, o=o, own=own: run(zig(), "clang", "-c", *flags, *own, s, "-o", o, env=env))
        all_of(jobs, 0.05, 0.95)
        new = work / to.name
        listed = work / "objects.rsp"
        listed.write_text("\n".join('"' + o.as_posix() + '"' for o in objects))
        if system == "mac":
            run(zig(), "cc", "-target", f"{arch}-macos.14.0", "-dynamiclib", "-undefined", "dynamic_lookup", "-Wl,-install_name,@rpath/" + to.name,
                "-o", new, f"@{listed}", env=env)
        elif system == "windows":
            form = {"arm64": "arm64", "x64": "i386:x86-64", "x86": "i386"}[machine()]
            run(zig(), "dlltool", "-m", form, "-d", KIT / "exports.def", "-l", work / "host.lib", env=env)
            under = "_" if machine() == "x86" else ""
            run(zig(), "lld-link", "/dll", "/lldmingw", f"/machine:{machine()}", "/entry:DllMainCRTStartup", "/export:psp_recomp_register", "/export:megpoid_kit,data",
                f"/out:{new}", f"@{listed}", work / "host.lib", env=env)
        else:
            names = work / "names"
            names.write_text("{ global: psp_recomp_register; megpoid_kit; local: *; };\n")
            run(zig(), "ld.lld", "-shared", "-Bsymbolic", "-z", "relro", "-z", "max-page-size=65536", f"--version-script={names}", "-soname", to.name,
                "-o", new, f"@{listed}", env=env)
        os.replace(new, to)
    progress(1)


def main():
    if sys.argv[4:] == ["--with-host"]:
        threading.Thread(target=stop_with_host, daemon=True).start()
    elif len(sys.argv) != 4:
        sys.exit(__doc__)
    if sys.argv[1] not in ("pc", "3ds", "ps2"):
        sys.exit(__doc__)
    what, source, to = sys.argv[1], Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve()
    try:
        if what == "pc":
            pc(source, to)
        else:
            sys.path.insert(0, str(KIT))
            import consoles
            consoles.make(what, source, to)
    except (Failed, OSError) as e:
        print(f"failed: {e}", flush=True)
        sys.exit(1)


if __name__ == "__main__":
    main()
