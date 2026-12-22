#include "preempt.h"

#include <psprecomp/cpu.h>

#define PATIENCE 0.03   /* seconds without a firmware call */

volatile unsigned preempt_due, preempt_calls;

/* At a jump, not a call, every register is live, and what runs during the wait may use them. */
void preempt(void) {
    preempt_due = 0;
    if (psp_threadman_intr_disabled()) return;
    const psp_cpu_state saved = psp_cpu;
    psp_threadman_yield();
    psp_cpu = saved;
}

void preempt_watch(double now) {
    static unsigned calls;
    static double since;
    if (calls != preempt_calls) {
        calls = preempt_calls;
        since = now;
        preempt_due = 0;
    } else if (now - since > PATIENCE) {
        since = now;
        preempt_due = 1;
    }
}
