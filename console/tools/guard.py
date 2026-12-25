"""Stops a program that takes too much memory:  guard.py <pid> <most GB> [log]
   Looks five times a second at what the system counts for it (its footprint, with what the graphics chip has and what is
   compressed), and at what is free on the whole computer: it also stops the program when less than a fifth is."""
import ctypes, os, signal, subprocess, sys, time

lib = ctypes.CDLL('/usr/lib/libproc.dylib')


def footprint(pid):
    b = (ctypes.c_uint64 * 64)()                    # rusage_info_v4: a 16-byte uuid, then numbers; the 8th is it
    return b[2 + 7] if lib.proc_pid_rusage(pid, 4, b) == 0 else None


def free():
    out = subprocess.run(['sysctl', '-n', 'kern.memorystatus_level'], capture_output=True, text=True).stdout
    return int(out or 100)


pid, most, peak, since = int(sys.argv[1]), float(sys.argv[2]) * 2**30, 0, time.time()
log = open(sys.argv[3], 'w') if len(sys.argv) > 3 else None
n = 0
while (m := footprint(pid)) is not None:
    peak = max(peak, m)
    if log and n % 10 == 0: print('%.1f s %.2f GB, %d%% free' % (time.time() - since, m / 2**30, free()), file=log, flush=True)
    if m > most or (n % 5 == 0 and free() < 20):
        os.kill(pid, signal.SIGKILL)
        print('guard: stopped it at %.1f GB after %.1f s (%d%% free)' % (m / 2**30, time.time() - since, free()))
        break
    n += 1
    time.sleep(0.2)
print('guard: at most %.1f GB' % (peak / 2**30))
