#include "state.h"

#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/recomp_rt.h>

#include <pthread.h>

/* In the rhythm game's object. */
#define SONG       0x37DCu
#define DIFFICULTY 0x37E0u
#define TALLY      0x1BF8u         /* where the score is kept */
/* In that: the score is SCORE * FACTOR + BONUS, as the game's own result screen adds it up. */
#define SCORE  0x04u
#define BONUS  0x08u
#define FACTOR 0x30u
#define COMBO  0x40u               /* the longest so far */

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static game_state g_now;
static uint32_t g_game, g_loaded;  /* the object, and until its music has been opened */
static int g_music = -1;

int state_on_song(void) {
    pthread_mutex_lock(&g_lock);
    g_game = g_loaded = psp_cpu.r[4];
    pthread_mutex_unlock(&g_lock);
    return 0;
}

void state_music_open(int id, double length) {
    pthread_mutex_lock(&g_lock);
    if (g_loaded) {
        g_music = id;
        g_now = (game_state){ .playing = 1, .song = (int)psp_read32(g_loaded + SONG), .difficulty = (int)psp_read32(g_loaded + DIFFICULTY), .length = length };
        g_loaded = 0;
    }
    pthread_mutex_unlock(&g_lock);
}

/* The score is read here, on the game's side, while its object is sure to be there. */
void state_music_at(int id, double at) {
    pthread_mutex_lock(&g_lock);
    if (id == g_music) {
        const uint32_t t = psp_read32(g_game + TALLY);
        g_now.at = at;
        if (t && psp_mem_ptr(t, COMBO + 4)) {
            const float score = psp_bits_to_f32(psp_read32(t + SCORE)) * psp_bits_to_f32(psp_read32(t + FACTOR)), bonus = psp_bits_to_f32(psp_read32(t + BONUS));
            if (score >= 0 && score < 1e8f && bonus > -1e8f && bonus < 1e8f) g_now.score = (int)score + (int)bonus;
            g_now.combo = (int)psp_read32(t + COMBO);
        }
    }
    pthread_mutex_unlock(&g_lock);
}

void state_music_close(int id) {
    pthread_mutex_lock(&g_lock);
    if (id == g_music) { g_now.playing = 0; g_music = -1; }
    pthread_mutex_unlock(&g_lock);
}

game_state state_read(void) {
    pthread_mutex_lock(&g_lock);
    const game_state s = g_now;
    pthread_mutex_unlock(&g_lock);
    return s;
}
