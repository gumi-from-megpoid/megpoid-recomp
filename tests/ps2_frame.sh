#!/bin/bash
# Builds build/test/ref/ps2_frame: see tests/ps2_frame.c
set -eu
cd "$(dirname "$0")/.."; O=build/test/ref; mkdir -p $O/include/psprecomp
console/headers.sh
cp build/console/include/psprecomp/*.h $O/include/psprecomp/
sed -e 's/#ifdef _EE .*/#if 1/' -e 's/return (void \*)(uintptr_t)(a & PSP_ADDR_MASK);/extern uint8_t *rt_memory; return rt_memory + (a \& 0x01FFFFFF);/' -e 's/? (void \*)(uintptr_t)at : NULL/? rt_ptr(at) : NULL/' console/rt/psprecomp/mem.h > $O/include/psprecomp/mem.h
{ cat console/rt/ge.c; echo 'void frame_run(uint32_t pc) { static list q; dirty_init(); q.used = 1; q.pc = pc; q.cb = ~0u; run(&q); }'
  echo 'psp_cpu_state *rt_ctx; int psp_threadman_intr_disabled(void) { return 0; } void psp_call_from_host(uint32_t a) { (void)a; } void psp_hle_register(uint32_t n, const char *l, const char *m, psp_hle_fn f) { (void)n; (void)l; (void)m; (void)f; } void rt_yield(void) {} int rt_may_wait(void) { return 0; } void psp_threadman_sleep_us(uint64_t u) { (void)u; } void gfx_flip(uint32_t a, uint32_t s, int f) { (void)a; (void)s; (void)f; }'; } > $O/ge.c
clang -O2 -g -Wall -Wno-unused-function -I$O/include -Iconsole/rt tests/ps2_frame.c $O/ge.c -o $O/ps2_frame -lm
