#!/usr/bin/env python3
"""The PS2 version's code for the vector unit (console/vfpu_runs.py) against psprecomp's functions, on this computer:
every run of the game's instructions with many random registers and memories. It needs console/to_ee.py to have run."""
import os, re, subprocess
os.chdir(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
O = "build/test/vfpu"; os.makedirs(O + "/psprecomp", exist_ok=True)
for h in os.listdir("build/console/include/psprecomp"): open(O + "/psprecomp/" + h, "w").write(open("build/console/include/psprecomp/" + h).read())
mem = open("console/rt/psprecomp/mem.h").read()
i = mem.index("static inline void *rt_ptr"); j = mem.index("}", i) + 1
open(O + "/psprecomp/mem.h", "w").write(mem[:i] + "extern unsigned char g_mem[];\nstatic inline void *rt_ptr(uint32_t a) { return g_mem + a; }" + mem[j:])
runs = [l.split() for l in open("build/console/ee/vfpu_calls.txt")]
ops = open("console/rt/vfpu_ops.c").read()
fused = open("build/console/ee/vfpu.inc").read()
c = ['#include "psprecomp/cpu.h"\n#include "psprecomp/mem.h"\n#include "psprecomp/vfpu.h"\n#include <stdio.h>\n#include <stdlib.h>',
     "static psp_cpu_state A, B; psp_cpu_state *rt_ctx; static uintptr_t rt_save[96]; static uint32_t R[32]; unsigned char g_mem[8192] __attribute__((aligned(16))); static unsigned char m0[8192], m1[8192];",
     "static uint32_t rt_ceil_c(uint32_t v) { return v; } static uint32_t rt_floor_c(uint32_t v) { return v; } static uint32_t rt_bitrev_c(psp_cpu_state *c, uint32_t v) { (void)c; return v; }",
     ops[ops.index("static void fix_vcmov"):ops.index("#include \"vfpu.inc")], fused]
at = {**{n: 4 * (n - 1) for n in range(2, 16)}, 24: 60, 25: 64, 29: 92}
for run in runs:
    body, moved = [], []
    for item in run[1:]:
        pc, where, call = item.split(":", 2)
        value = "0"
        if where.isdigit(): value = "R[%s]" % where; moved.append(int(where))
        elif where != "-": b, d = re.match(r"(\d+)([+-]\d+)", where).groups(); value = "R[%s] + %s" % (b, d)
        body.append("{ uint32_t value = %s; (void)value; %s }" % (value, call))
    c.append("static void calls_%s(void) { %s }" % (run[0], " ".join(body)))
    c.append("static const uint32_t moved_%s = %du;" % (run[0], sum(1 << n for n in set(moved))))
c.append("static const struct { const char *name; void (*calls)(void); void (*run)(psp_cpu_state *, uint32_t); const uint32_t *moved; } T[] = {")
c += ['{ "%s", calls_%s, vrun_%s, &moved_%s },' % ((r[0],) * 4) for r in runs]
c.append("""};
static float some(void) { static const float F[] = { 0, 1, -1, .5f, 2 }; const int k = rand(); return k % 9 < 5 ? F[k % 9] : (float)(rand() % 20001 - 10000) / 5000.0f; }
static int near(const float *a, const float *b, int n) { for (int i = 0; i < n; i++) if (memcmp(a + i, b + i, 4) && !(fabsf(a[i] - b[i]) <= 1e-5f * (1 + fabsf(a[i]))) && !(a[i] != a[i] && b[i] != b[i])) return i; return -1; }
static const int AT[32] = { %s };
int main(void) {
    int bad = 0, n = 0;
    for (unsigned t = 0; t < sizeof T / sizeof *T; t++) for (int k = 0; k < 2000; k++, n++) {
        for (int i = 0; i < 128; i++) A.v[i] = B.v[i] = some();
        A.vfpu_cc = B.vfpu_cc = (uint32_t)rand() & 63;
        for (int i = 0; i < 2048; i++) { const float f = some(); memcpy(m0 + i * 4, &f, 4); }
        for (int r = 2; r < 32; r++) {
            const float f = some(); uint32_t bits_of; memcpy(&bits_of, &f, 4);
            const int value = *T[t].moved >> r & 1;
            R[r] = value ? bits_of : (uint32_t)(1024 + rand() % 24 * 256);
            if (AT[r]) rt_save[AT[r]] = value ? R[r] : (uintptr_t)g_mem + R[r];
        }
        memcpy(g_mem, m0, 8192); psp_vfpu_reset(); rt_ctx = &A; T[t].calls(); memcpy(m1, g_mem, 8192);
        memcpy(g_mem, m0, 8192); psp_vfpu_reset(); rt_ctx = &B; T[t].run(&B, 0);
        const int v = near(A.v, B.v, 128), m = near((float *)m1, (float *)g_mem, 2048);
        if (v >= 0 || m >= 0 || A.vfpu_cc != B.vfpu_cc) { if (bad++ < 10) printf("%%s differs: register %%d (%%g, %%g), memory %%d, conditions %%X %%X\\n", T[t].name, v, v < 0 ? 0 : A.v[v], v < 0 ? 0 : B.v[v], m, A.vfpu_cc, B.vfpu_cc); break; }
    }
    printf("%%zu runs of instructions, %%d tries, %%d differ\\n", sizeof T / sizeof *T, n, bad);
    return bad != 0;
}""".replace("%%", "%").replace("{ %s }", "{ " + ", ".join(str(at.get(i, 0)) for i in range(32)) + " }"))
open(O + "/t.c", "w").write("\n".join(c))
subprocess.run(["cc", "-O1", "-w", "-ffp-contract=off", "-I" + O, "-Dpsp_vtfm=toolkit_vtfm", "-c", "third_party/psprecomp/src/vfpu.c", "-o", O + "/vfpu.o"], check=True)     # as CMakeLists.txt does
subprocess.run(["cc", "-O1", "-w", "-ffp-contract=off", "-I" + O, O + "/t.c", O + "/vfpu.o", "src/host/vtfm.c", "-o", O + "/t", "-lm"], check=True)
raise SystemExit(subprocess.run([O + "/t"]).returncode)
