/* What runs the game on a console: the translated program (game.s), psprecomp's firmware functions, and what is here.
 * Every platform gives the functions of the last part. */
#ifndef MEGPOID_RT_H
#define MEGPOID_RT_H
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <stddef.h>
#include <stdint.h>

/* The program's memory: from RT_LOW to RT_HIGH, with its data at RT_DATA. The space of its code, below, is not used. */
#define RT_DATA (0x08C3F928u - RT_SHIFT)
#define RT_HIGH (0x0A000000u - RT_SHIFT)
#define RT_END  (0x0A200000u - RT_SHIFT)    /* of the video memory behind it */

/* ---- the kernel (kernel.c) */
void rt_start(const char *data);                            /* loads the data, starts the game and runs its threads. Does not return until rt_stop */
void rt_stop(const char *why);
void plat_watch(uint64_t now);      /* every few milliseconds, whatever goes on */
void rt_threads(void);                          /* logs what every thread is doing */
void rt_poll(void);                             /* wakes who is due, and lets a thread of higher priority run */
extern volatile int rt_quit;
extern uint32_t rt_vblanks;
#ifndef _EE
extern uint32_t rt_seen[2];     /* what these two of the game's routines were last called for (console/to_arm.py): a song's scene, each frame, and its rhythm game */
#endif
uint32_t rt_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2);   /* a function of the game's, as a callback */

/* ---- sound and movie (atrac.c, movie.c) */
void adpcm_decode(int16_t *out, const uint8_t *frame, int channels);    /* 2048 samples, always in stereo */

/* ---- assembly */
void rt_switch(void **from, void *to);
void rt_enter_guest(psp_cpu_state *ctx, void *code);
void *rt_stack_new(void *top, void (*fn)(void)); /* a stack that rt_switch goes on with at fn */
void *rt_code(uint32_t addr);                   /* where a function of the PSP's is here, or NULL */

/* ---- instructions that C does (kernel.c) */
uint32_t rt_bitrev_c(psp_cpu_state *c, uint32_t v);
uint32_t rt_floor_c(uint32_t v);
uint32_t rt_ceil_c(uint32_t v);

/* ---- the graphics (ge.c), over gfx.h */
void ge_frame_end(void);
/* A 3DS has a second processor that can read the lists while the game goes on, as the PSP's graphics chip does. */
#ifdef __3DS__
extern volatile int ge_busy;                    /* it is at one */
extern int ge_helped;                           /* there is one */
void ge_work(void);                             /* its part: reads the list it was given */
void plat_help(void);                           /* the platform has it do ge_work */
void rt_wait_list(void);                        /* until it is done; other threads go on */
#else
enum { ge_busy = 0, ge_helped = 0 };
static inline void rt_wait_list(void) {}
#endif

/* ---- where the time goes, in a test build (kernel.c): all of it is on the account of one zone or another */
enum { Z_GAME, Z_IDLE, Z_KERNEL, Z_LIST, Z_DRAW, Z_TEXTURE, Z_MESH, Z_BEGIN, Z_END, Z_OTHER, Z_IMPORTS = 16 };
#if defined(SCRIPT) && defined(__3DS__) && !defined(QUIET)
int rt_zone(int z);                             /* gives the one there was */
#else
static inline int rt_zone(int z) { return z; }
#endif

/* ---- the platform's */
uint64_t plat_us(void);                         /* a clock */
void rt_yield(void);                              /* long work of C's calls this now and then */
int rt_may_wait(void);                           /* whether the running thread may be made to wait now */
void english_frame(void);                       /* a picture is done; see console/ps2/english.h */
void rt_flipped(void);                          /* a PS2: the running thread is the one that draws */
extern uint32_t rt_pace;                        /* and how many of the screen's refreshes each of its pictures stays */
uint32_t plat_vblanks(void);                   /* the screen's refreshes so far. plat_idle ends at one */
void plat_idle(uint64_t us);                    /* no thread wants to run for this long, or until something happens */
void plat_log(const char *line);
void plat_pad(uint32_t *buttons, uint8_t *x, uint8_t *y);
#endif
