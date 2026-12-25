/* See name.h. */
#include "name.h"
#include "osk.h"
#include "settings.h"
#include "text.h"
#include "../port/port.h"

#include <string.h>

#define KEY "player_name"

void name_fit(const char *name, char out[NAME_SIZE]) {
    void *pool = pool_in();
    uint16_t in[NAME_SIZE], fit[NAME_SIZE];
    const char *s = str_trim(name);
    int n = 0, bytes = 0;
    char *to = out;
    for (uint32_t c; n < NAME_SIZE - 1 && (c = str_letter(&s)); ) if (c < 0x10000) in[n++] = (uint16_t)c;
    n = osk_fit(in, n, NAME_SIZE - 1, fit);
    for (int i = 0; i < n && (bytes += sjis_of(fit[i]) > 0xFF ? 2 : 1) < NAME_SJIS; i++) to += str_put(fit[i], to);
    *to = 0;
    for (char *end = to; end > out && end[-1] == ' '; ) *--end = 0;
    pool_out(pool);
}

void name_chosen(char out[NAME_SIZE]) {
    char kept[NAME_SIZE * 2];
    settings_text(KEY, kept, sizeof kept);          /* a file anybody can write in */
    name_fit(kept, out);
}

int name_for_game(char out[NAME_SJIS]) {
    char name[NAME_SIZE];
    name_chosen(name);
    void *pool = pool_in();
    memset(out, 0, NAME_SJIS);
    strncpy(out, str_to_sjis(name), NAME_SJIS - 1);
    pool_out(pool);
    return *out != 0;
}

static void ask(const char *hint) {
    char now[NAME_SIZE];
    name_chosen(now);
    osk_prompt_text(text_english() ? "Player name" : "プレイヤー名", hint, now, NAME_SJIS - 2);
}

void name_ask(void) { ask(text_english() ? "Leave empty to use your in-game nickname." : "空欄にするとゲーム内のニックネームになります。"); }
void name_ask_first(void) { ask(text_english() ? "Shown in online play and the online ranking." : "オンラインプレイとオンラインランキングで表示されます。"); }

int name_asked(void) {
    char typed[NAME_SIZE * 2], name[NAME_SIZE];
    const int a = osk_prompted_text(typed, sizeof typed);
    if (a < 0) return 0;
    if (a) { name_fit(typed, name); settings_set_text(KEY, name); }
    return 1;
}
