#!/usr/bin/env python3
"""The 3DS version's routines of the vector library (whole() in console/vfpu_runs.py) against the same made for the general way, on this
computer, with random matrices, also where the result goes over what it is made of. It needs console/to_arm.py to have run."""
import os, re, subprocess
os.chdir(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
O = "build/test/vfpu_whole"; os.makedirs(O, exist_ok=True)
s = open("build/console/arm/vfpu.inc").read()
general = open("build/console/arm/vfpu_check.inc").read()
game = open("build/console/arm/game.s").read()
head = s[:s.index("#define V float")]
names = re.findall(r"^void vwhole_([0-9A-F]+)\(", s, re.M)
c = ["#include <stdio.h>\n#include <stdlib.h>\ntypedef struct { float v[128]; uint32_t r[32]; } psp_cpu_state;\nstatic unsigned char g_mem[4096] __attribute__((aligned(16)));",
     "#define PLACE(a) ((float *)(g_mem + (a)))", "#define V float *const v = ctx->v; (void)v"]
for n in names:
    run = next(m[0] for a in range(0, 12, 4) if (m := re.search(r"^void vrun_%08X\(.*?^\}" % (int(n, 16) + a), general, re.M | re.S)) or (a == 8 and exit("no run for " + n)))
    c.append(re.sub(r"\(\((ctx->r\[\d+\]) \+ (\d+)\) & 0x3FFFFFFFu\)", r"((uintptr_t)g_mem + \1 + \2)", re.sub(r"vrun_\w+", "vrun_" + n, run)))
c.append(s[s.index("#define AT(a, i)"):])
c.append("static const struct { const char *name; void (*run)(psp_cpu_state *, uint32_t); void (*whole)(uint32_t, uint32_t, uint32_t, uint32_t); int bits; } T[] = {")
for n in names: c.append('{ "%s", vrun_%s, vwhole_%s, %d },' % (n, n, n, "vmov r3" in game[(i := game.index("\n.L%s:" % n)):i + 60]))
c.append("""};
int main(void) {
    static psp_cpu_state x; static unsigned char m0[4096], m1[4096]; int bad = 0, n = 0;
    for (unsigned t = 0; t < sizeof T / sizeof *T; t++) for (int k = 0; k < 20000; k++, n++) {
        for (int i = 0; i < 1024; i++) { const float f = (float)(rand() % 20001 - 10000) / 3000.0f; memcpy(m0 + i * 4, &f, 4); }
        for (int i = 0; i < 128; i++) x.v[i] = 99;
        for (int r = 4; r < 8; r++) x.r[r] = (uint32_t)(rand() % 4 * 64);
        if (T[t].bits) { const float f = (float)(rand() % 200) / 50; memcpy(&x.r[8], &f, 4); x.r[7] = x.r[8]; }
        memcpy(g_mem, m0, 4096); T[t].run(&x, 0); memcpy(m1, g_mem, 4096);
        memcpy(g_mem, m0, 4096);
        { uint32_t d = x.r[7]; T[t].whole(x.r[4], x.r[5], x.r[6], d); }
        int at = -1;
        for (int i = 0; i < 1024; i++) if (memcmp(m1 + i * 4, g_mem + i * 4, 4)) { float a, b; memcpy(&a, m1 + i * 4, 4); memcpy(&b, g_mem + i * 4, 4); if (!(a == b) && !(a != a && b != b)) at = i; }
        if (at >= 0) { bad++; printf("%s differs at %d\\n", T[t].name, at); break; }
    }
    printf("%zu routines, %d tries, %d differ\\n", sizeof T / sizeof *T, n, bad);
    return bad != 0;
}""")
# only the first two pointers are places where a value is handed over in the last register
text = "\n".join([head] + c).replace("float *const p0 = PLACE(a0), *const p1 = PLACE(a1), *const p2 = PLACE(a2), *const p3 = PLACE(a3);", "float *const p0 = PLACE(a0), *const p1 = PLACE(a1), *const p2 = PLACE(a2), *const p3 = PLACE(a3 & 4095);")
open(O + "/t.c", "w").write(text)
subprocess.run(["cc", "-O1", "-w", "-ffp-contract=off", "-fno-strict-aliasing", O + "/t.c", "-o", O + "/t", "-lm"], check=True)
raise SystemExit(subprocess.run([O + "/t"]).returncode)
