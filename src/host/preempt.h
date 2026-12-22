/* Taking the CPU from a thread that spins.
 *
 * On the console a thread that polls memory in a loop is interrupted by the ones it waits for.
 * psprecomp switches threads only in firmware calls, so there such a loop never ends: closing a
 * movie is one. generated.h has the generated code look here at every backward jump. */
#ifndef MEGPOID_PREEMPT_H
#define MEGPOID_PREEMPT_H

#include <psprecomp/hle.h>

extern volatile unsigned preempt_due;     /* the running thread should let others run */
extern volatile unsigned preempt_calls;   /* firmware calls made */

void preempt(void);
void preempt_watch(double now);           /* seconds; from the host's main loop */

#endif
