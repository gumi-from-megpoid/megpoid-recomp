/* The PSP's graphics as a console's renderer gets them from ge.c: the state as the lists set it, and each primitive. */
#ifndef MEGPOID_GFX_H
#define MEGPOID_GFX_H
#include <stdint.h>

/* The commands of a display list that keep something: their last argument is ge.reg[command]. */
enum { GE_VADDR = 0x01, GE_IADDR = 0x02, GE_BASE = 0x10, GE_VTYPE = 0x12, GE_REGION1 = 0x15, GE_REGION2 = 0x16, GE_LTE = 0x17, GE_LIGHT = 0x18, GE_CPE = 0x1C, GE_BCE = 0x1D,
    GE_TME = 0x1E, GE_FGE = 0x1F, GE_DTE = 0x20, GE_ABE = 0x21, GE_ATE = 0x22, GE_ZTE = 0x23, GE_STE = 0x24, GE_AAE = 0x25, GE_LOE = 0x28, GE_WEIGHT = 0x2C,
    GE_XSCALE = 0x42, GE_YSCALE, GE_ZSCALE, GE_XPOS, GE_YPOS, GE_ZPOS, GE_USCALE, GE_VSCALE, GE_UOFFSET, GE_VOFFSET, GE_OFFSETX, GE_OFFSETY,
    GE_SHADE = 0x50, GE_RNORM = 0x51, GE_CMAT = 0x53, GE_EMC, GE_AMC, GE_DMC, GE_SMC, GE_AMA, GE_SPOW = 0x5B, GE_ALC, GE_ALA, GE_LMODE, GE_LTYPE = 0x5F, GE_LPOS = 0x63, GE_LDIR = 0x6F,
    GE_LATT = 0x7B, GE_LSPOT = 0x87, GE_LCUT = 0x8B, GE_LCOLOR = 0x8F, GE_CULL = 0x9B, GE_FBP, GE_FBW, GE_ZBP, GE_ZBW, GE_TBP0 = 0xA0, GE_TBW0 = 0xA8, GE_CBP = 0xB0, GE_CBPH,
    GE_TSIZE0 = 0xB8, GE_TMAP = 0xC0, GE_TSHADE = 0xC1, GE_TMODE = 0xC2, GE_TPSM, GE_CLOAD, GE_CMODE, GE_TFLT, GE_TWRAP, GE_TLEVEL, GE_TFUNC, GE_TEC, GE_TFLUSH, GE_TSYNC,
    GE_FFAR, GE_FDIST, GE_FCOL, GE_PSM = 0xD2, GE_CLEAR, GE_SCISSOR1, GE_SCISSOR2, GE_NEARZ, GE_FARZ, GE_CTST, GE_CREF, GE_CMSK, GE_ATST, GE_STST, GE_SOP, GE_ZTST, GE_ALPHA,
    GE_SFIX, GE_DFIX, GE_ZMSK = 0xE7, GE_PMSKC, GE_PMSKA };

enum { D_WORLD = 1, D_VIEW = 2, D_PROJ = 4, D_BONE = 8, D_CLUT = 16, D_LIGHT = 32, D_TEXTURE = 64, D_PORT = 128, D_STATE = 256, D_ALL = 511 };

typedef struct {
    uint32_t reg[256];
    float world[12], view[12], proj[16], bone[96], tgen[12];    /* by columns */
    uint32_t dirty;                 /* D_*: changed since the renderer last cleared it */
    uint32_t vaddr, iaddr;
    uint32_t clut_addr, clut_bytes; /* the palette as last loaded, copied to clut[] */
    uint32_t clut_serial;           /* counts the loads */
    uint8_t clut[1024];
} ge_state;
extern ge_state ge;

static inline float ge_float(uint32_t cmd) { union { uint32_t u; float f; } c; c.u = ge.reg[cmd] << 8; return c.f; }

/* A vertex's parts, by VTYPE: the offset of each and the size of all. */
typedef struct { uint8_t weight, tex, color, normal, pos, size, weights; } ge_layout;
const ge_layout *ge_layout_of(uint32_t vtype);

int  gfx_init(void);
void gfx_draw(int prim, uint32_t count, const void *vertices, const void *indices);
void gfx_copy(uint32_t from, uint32_t from_stride, uint32_t to, uint32_t to_stride, uint32_t w, uint32_t h, uint32_t bpp);    /* bytes, pixels */
void gfx_finish(void);                                      /* the end of a list */
void gfx_flip(uint32_t addr, uint32_t stride, int format);  /* shows a picture */
#ifdef _EE
int gfx_palette(uint32_t addr, const void *from, uint32_t bytes);      /* the colours for what follows; whether they are new */
#endif
void gfx_touched(uint32_t addr, uint32_t size);             /* the program wrote there; size 0: it may have, anywhere */
void gfx_copied(uint32_t addr, uint32_t size);              /* the same, but it may well be what was there before */
void gfx_written(void);                                     /* a 3DS: before each list; what was written until now counts for it */
void gfx_movie(uint32_t addr, const void *picture);         /* a picture of the movie, for the game's buffer at addr; NULL: there are none any more */
#endif
