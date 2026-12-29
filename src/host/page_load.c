#include "page.h"
#include "settings.h"
#include "welcome.h"

#include "../port/port.h"

#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LARGEST 0x80000u

/* SongFixV0.1.bps: fixes the ~+0.25 BPM timing float in all 31 SCENEDATA/S0xx/S0xx.MBITS files. */
static const struct { uint32_t size, off, orig, fixed; } SONG_FIX[] = {
    { 0x0BD04u, 0x00E8u, 0x43160000u, 0x4315C000u }, /* S000.MBITS: 150.0000 -> 149.75 */
    { 0x2318Cu, 0x01D8u, 0x42BE0013u, 0x42BD8000u }, /* S001.MBITS: 95.0001 -> 94.75 */
    { 0x28C98u, 0x01B8u, 0x4304FFFDu, 0x4304C000u }, /* S002.MBITS: 133.0000 -> 132.75 */
    { 0x34F00u, 0x01B8u, 0x430FFFF8u, 0x430FC000u }, /* S003.MBITS: 143.9999 -> 143.75 */
    { 0x24418u, 0x01A0u, 0x4304002Fu, 0x4303C000u }, /* S004.MBITS: 132.0007 -> 131.75 */
    { 0x21CE8u, 0x01A0u, 0x430F0009u, 0x430EC000u }, /* S005.MBITS: 143.0001 -> 142.75 */
    { 0x56F0Cu, 0x0170u, 0x43480000u, 0x4347C000u }, /* S006.MBITS: 200.0000 -> 199.75 */
    { 0x3BE90u, 0x186Cu, 0x42A00000u, 0x429F8000u }, /* S007.MBITS: 80.0000 -> 79.75 */
    { 0x2DCB8u, 0x01C0u, 0x42E00023u, 0x42DF8000u }, /* S008.MBITS: 112.0003 -> 111.75 */
    { 0x4C528u, 0x01D8u, 0x43060017u, 0x4305C000u }, /* S009.MBITS: 134.0004 -> 133.75 */
    { 0x2796Cu, 0x0190u, 0x432F0005u, 0x432EC000u }, /* S010.MBITS: 175.0001 -> 174.75 */
    { 0x48530u, 0x0190u, 0x43180015u, 0x4317C000u }, /* S011.MBITS: 152.0003 -> 151.75 */
    { 0x2949Cu, 0x01A4u, 0x4310000Fu, 0x430FC000u }, /* S012.MBITS: 144.0002 -> 143.75 */
    { 0x3B980u, 0x01A0u, 0x42D1FFF6u, 0x42D18000u }, /* S013.MBITS: 104.9999 -> 104.75 */
    { 0x28CACu, 0x01B0u, 0x42F00000u, 0x42EF8000u }, /* S014.MBITS: 120.0000 -> 119.75 */
    { 0x56F70u, 0x01A8u, 0x42FDFFFEu, 0x42FD8000u }, /* S015.MBITS: 127.0000 -> 126.75 */
    { 0x31EE0u, 0x0180u, 0x42F4002Au, 0x42F38000u }, /* S016.MBITS: 122.0003 -> 121.75 */
    { 0x4E320u, 0x01B8u, 0x4304001Cu, 0x4303C000u }, /* S017.MBITS: 132.0004 -> 131.75 */
    { 0x2C618u, 0x01A0u, 0x43480000u, 0x4347C000u }, /* S018.MBITS: 200.0000 -> 199.75 */
    { 0x2C93Cu, 0x01C8u, 0x4343000Du, 0x4342C000u }, /* S019.MBITS: 195.0002 -> 194.75 */
    { 0x47FF0u, 0x0170u, 0x43110002u, 0x4310C000u }, /* S020.MBITS: 145.0000 -> 144.75 */
    { 0x40958u, 0x0178u, 0x43250029u, 0x4324C000u }, /* S021.MBITS: 165.0006 -> 164.75 */
    { 0x46EB8u, 0x0224u, 0x43480000u, 0x4347C000u }, /* S022.MBITS: 200.0000 -> 199.75 */
    { 0x5CC44u, 0x01B0u, 0x4352000Eu, 0x4351C000u }, /* S023.MBITS: 210.0002 -> 209.75 */
    { 0x4DDF4u, 0x0180u, 0x43160000u, 0x4315C000u }, /* S024.MBITS: 150.0000 -> 149.75 */
    { 0x4A10Cu, 0x0190u, 0x42E60004u, 0x42E58000u }, /* S025.MBITS: 115.0000 -> 114.75 */
    { 0x52EC8u, 0x01F8u, 0x4339000Cu, 0x4338C000u }, /* S026.MBITS: 185.0002 -> 184.75 */
    { 0x55EF8u, 0x0220u, 0x43670049u, 0x4366C000u }, /* S027.MBITS: 231.0011 -> 230.75 */
    { 0x57538u, 0x0190u, 0x4322000Bu, 0x4321C000u }, /* S028.MBITS: 162.0002 -> 161.75 */
    { 0x2D5F0u, 0x0160u, 0x43240013u, 0x4323C000u }, /* S029.MBITS: 164.0003 -> 163.75 */
    { 0x3EB74u, 0x01B0u, 0x4304001Cu, 0x4303C000u }, /* S030.MBITS: 132.0004 -> 131.75 */
};

static int apply_song_fix(uint8_t *d, uint32_t n) {
    const int on = settings_get(SET_SONG_FIX);
    for (size_t i = 0; i < sizeof SONG_FIX / sizeof *SONG_FIX; i++) {
        if (n != SONG_FIX[i].size || SONG_FIX[i].off + 4 > n) continue;
        uint32_t cur;
        memcpy(&cur, d + SONG_FIX[i].off, 4);
        if (cur != SONG_FIX[i].orig && cur != SONG_FIX[i].fixed) continue;
        const uint32_t want = on ? SONG_FIX[i].fixed : SONG_FIX[i].orig;
        memcpy(d + SONG_FIX[i].off, &want, 4);
        if (getenv("MEGPOID_SONGFIX_LOG"))
            fprintf(stderr, "songfix: size=0x%X off=0x%X 0x%08X -> 0x%08X (on=%d)\n", n, SONG_FIX[i].off, cur, want, on);
        return 1;
    }
    return 0;
}

/* A tree's file is its magic, three chunks (the tree, its strings, their hashes) and four bytes. */
static uint32_t size_of(uint32_t at) {
    uint32_t n = 12;
    for (int chunk = 0; chunk < 3; chunk++) {
        if (!psp_mem_ptr(at + n, 8)) return 0;
        const uint32_t size = psp_read32(at + n + 4);
        if (size > LARGEST) return 0;
        n += 8 + size;
        if (n > LARGEST) return 0;
    }
    return n + 4;
}

int page_on_load(void) {
    const uint32_t at = psp_cpu.r[4];
    const uint8_t *head = psp_mem_ptr(at, 12);
    if (!head || memcmp(head, "\"\"\"\"BIMV01", 10)) return 0;
    const uint32_t n = size_of(at);
    uint8_t *d = n ? psp_mem_ptr(at, n) : NULL;
    if (!d) return 0;
    if (apply_song_fix(d, n)) return 0;
    if (!memmem(d, n, "UserControl", 11)) return 0;
    bimv *root = bimv_read(d, n);
    if (root && page_edit(root)) {
        /* With nothing to load, there is nothing to choose either. */
        const int alone = !save_there() && page_hide_start(root);
        size_t size;
        uint8_t *now = bimv_write(root, &size);
        if (now && size <= n) { memcpy(d, now, size); if (alone) welcome_new_game(); }
        else fprintf(stderr, "page: %s does not fit in its place\n", bimv_text(root->item[1], "Class"));
        free(now);
    }
    bimv_free(root);
    return 0;
}
