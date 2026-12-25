/* The way from the main menu to a song and back, taken by the program instead of the player: the versus
 * play and the measuring of the graphics start songs with it. On the game's thread. */
#ifndef MEGPOID_STAGE_H
#define MEGPOID_STAGE_H

typedef enum { AT_ELSEWHERE, AT_MENU, AT_LIST, AT_SONG } stage_place;
stage_place stage_where(void);

/* The page of the main menu goes, and the pictures behind it stay; and it comes back. */
void stage_hide_menu(void);
void stage_show_menu(void);
/* Opens one of the game's pages. */
void stage_open_page(const char *uri);

typedef enum {
    STAGE_IDLE,
    STAGE_GOING,        /* on the way to the song: it is found and loaded */
    STAGE_READY,        /* all of it is there: it waits for stage_go */
    STAGE_PLAYING,
    STAGE_OVER,         /* played, on the way out */
} stage_step;

/* Plays the song with this number (song_number) at a difficulty of 1 to 4, from the main menu or the list of
 * songs. It cannot be lost nor paused, and its results are not shown. 0 if there is no such song. */
int  stage_play(int song, int difficulty);
/* The same, but it does not count as played. */
int  stage_try(int song, int difficulty);
void stage_go(void);
/* Leaves it before its end. */
void stage_stop(void);
stage_step stage_now(void);
/* From the list of songs to the main menu. 0 if it cannot yet. */
int  stage_home(void);
/* Whether the page the player is at has been there long enough to do something with it. */
int  stage_settled(void);
/* The first song the player has. */
int  stage_any_song(void);

/* The song's object, from STAGE_READY to STAGE_OVER; otherwise 0. */
unsigned stage_rhythm(void);
/* How far apart the lanes are and the middle of all of them, in the PSP's pixels, for songs begun from here. */
void stage_lanes(float apart, float middle);

/* Hooks, see tools/fix_generated.py. */
int stage_on_frame(void);       /* once for every frame: the parts of the host that live on this thread */
int stage_on_menu(void);
int stage_on_list(void);
int stage_on_song(void);
int stage_on_pause(void);
int stage_on_life(void);
int stage_on_lanes(void);

#endif
