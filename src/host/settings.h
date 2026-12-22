/* What the player has chosen: kept in <data dir>/settings.ini, changed in the settings menu. Every
 * value is a whole number and can be read from any thread. */
#ifndef MEGPOID_SETTINGS_H
#define MEGPOID_SETTINGS_H

#include <stdint.h>

typedef enum {
    SET_RESOLUTION,    /* 0 as sharp as the window, else a multiple of 480x272 */
    SET_SUPERSAMPLE,   /* 0 off, 1 twice the resolution each way */
    SET_MSAA,          /* 0 off, 1 2x, 2 4x, 3 8x */
    SET_FPS,           /* 0 the game's 60, 1 the display's */
    SET_SMOOTH,        /* draw frames between the game's own */
    SET_VSYNC,
    SET_FILTER,        /* 3D textures: 0 as on the PSP, 1 smooth, 2 also sharp at an angle */
    SET_GRAPHICS,      /* menu graphics and text: 0 the PSP's, 1 redrawn */
    SET_ASPECT,        /* 0 the PSP's shape, 1 fill the window */
    SET_FULLSCREEN,
    SET_SHOW_FPS,
    SET_ICONS,         /* button pictures: 0 follow the controller, then input.h's kinds + 1 */
    SET_DISCORD,
    SET_LANGUAGE,      /* 0 Japanese, 1 English */
    SET_DUMP,          /* save the game's textures as pictures, for those who make mods */
    SET_COUNT
} setting;

typedef struct {
    const char *key;
    int first;         /* what it is until chosen */
    int count;         /* how many choices */
} setting_kind;
extern const setting_kind SETTINGS[SET_COUNT];

/* Reads the file; MEGPOID_SET="key=1 key=2" overrides it for one run. */
void settings_start(const char *data_dir);
int  settings_get(setting which);
void settings_set(setting which, int value);     /* saves */
/* Counts every change, so that others can notice one. */
unsigned settings_changes(void);

/* Other lines of the file: the buttons, the mods that are off. "" if there is none. */
void settings_text(const char *key, char *out, int size);
void settings_set_text(const char *key, const char *value);   /* saves; "" removes it */

/* Where the game's data and the player's files are. */
const char *settings_data_dir(void);

#endif
