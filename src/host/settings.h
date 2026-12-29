/* What the player has chosen: kept in <data dir>/settings.ini, changed in the settings menu. Every
 * value is a whole number and can be read from any thread. */
#ifndef MEGPOID_SETTINGS_H
#define MEGPOID_SETTINGS_H

#include <stdint.h>

typedef enum {
    SET_RESOLUTION,    /* 0 as sharp as the window, else a multiple of 480x272 */
    SET_SUPERSAMPLE,   /* 0 off, 1 twice the resolution each way */
    SET_MSAA,          /* 0 off, 1 2x, 2 4x, 3 8x */
    SET_FPS,           /* pictures a second: see pace.h */
    SET_SMOOTH,        /* draw frames between the game's own */
    SET_VSYNC,
    SET_FILTER,        /* 3D textures: 0 as on the PSP, 1 smooth, 2 also sharp at an angle */
    SET_GRAPHICS,      /* menu graphics and text: 0 the PSP's, 1 redrawn */
    SET_ASPECT,        /* 0 the PSP's shape, 1 fill the window, 2 4:3 */
    SET_FULLSCREEN,
    SET_SHOW_FPS,
    SET_ICONS,         /* button pictures: 0 follow the controller, then input.h's kinds + 1 */
    SET_DISCORD,
    SET_SCORES,        /* the best scores go to the online ranking */
    SET_LANGUAGE,      /* 0 Japanese, 1 English: the first time, what the system speaks */
    SET_DUMP,          /* save the game's textures as pictures, for those who make mods */
    SET_UNLOCK,        /* everything in the game is open, but not in the saved game */
    SET_LYRICS,        /* the words of a song: 0 as written, 1 in Latin letters, 2 English */
    SET_SUBTITLES,     /* what GUMI says, at the foot of the window */
    SET_TOUCH,         /* buttons on the screen: 0 when it is touched, 1 always, 2 never */
    SET_TOUCH_SIZE,    /* 0 small, 1 medium, 2 large */
    SET_TOUCH_ALPHA,   /* 0 faint, 1 medium, 2 strong */
    SET_FT_SHADER,     /* 0 original, 1 Project Diva Future Tone style shader */
    SET_DIVA_SOUND,    /* 0 original note sound, 1 Project DIVA note sound (DivaNoteSound.VAG) */
    SET_UPDATE_SILENCE,/* 0 check GitHub releases on launch, 1 silence update prompt forever */
    SET_VOL_BGM,       /* 0..10: BGM volume in 10% steps */
    SET_VOL_SE,        /* 0..10: Menu SE volume in 10% steps */
    SET_VOL_GAME_SE,   /* 0..10: Rhythm game SE volume in 10% steps */
    SET_SONG_FIX,      /* 0 original song timings, 1 SongFixV0.1 BPM timing fix */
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
/* Whether the file had it already; and what it is to be if not, which counts as chosen from here on. */
int  settings_known(setting which);
void settings_first(setting which, int value);
/* Counts every change, so that others can notice one. */
unsigned settings_changes(void);

/* Other lines of the file: the buttons, the mods that are off. "" if there is none. */
void settings_text(const char *key, char *out, int size);
void settings_set_text(const char *key, const char *value);   /* saves; "" removes it */

/* Where the game's data and the player's files are. */
const char *settings_data_dir(void);

#endif
