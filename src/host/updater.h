/* In-game client updater backed by GitHub Releases. */
#ifndef MEGPOID_UPDATER_H
#define MEGPOID_UPDATER_H

/* Called once at startup after settings_start(). Checks GitHub Releases on a background thread
 * unless SET_UPDATE_SILENCE is enabled. */
void updater_start(void);

/* Called from the Settings -> General menu. Always checks regardless of SET_UPDATE_SILENCE. */
void updater_check_now(void);

/* Called from stage_on_frame() on the game thread to present prompts / results safely. */
void updater_frame(void);

/* Returns non-zero if a newer release has been discovered, writing its tag into `out`. */
int updater_available(char *out, int size);

/* Exposed for unit tests. */
int updater_compare_versions(const char *a, const char *b);
int updater_parse_release(const char *json, const char *asset_suffix,
                          char *tag_out, int tag_size,
                          char *html_url_out, int html_size,
                          char *asset_url_out, int asset_size);
const char *updater_platform_suffix(void);

#endif
