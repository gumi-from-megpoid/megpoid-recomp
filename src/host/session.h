/* The game's co-op, over link.h. Its own network code spoke to PSPs in the same room: it gives up on
 * whoever takes longer to answer than those do. All of it below "these are the values we share" is
 * replaced here. The song's screen has room for four players and its tables for two; here they have
 * four. */
#ifndef MEGPOID_SESSION_H
#define MEGPOID_SESSION_H

/* Hooks, see tools/fix_generated.py. The room: what the pages of the co-op ask for. */
int session_on_open(void);
int session_on_close(void);
int session_on_create(void);
int session_on_find(void);
int session_on_join(void);
int session_on_leave(void);
int session_on_shut(void);
int session_on_update(void);
int session_on_dialog(void);
int session_on_switch(void);
/* The session: who is there, what time it is, small values. */
int session_on_active(void);
int session_on_time(void);
int session_on_me(void);
int session_on_host(void);
int session_on_there(void);
int session_on_here(void);
int session_on_count(void);
int session_on_get(void);
int session_on_set(void);
int session_on_quit(void);
int session_on_quality(void);
int session_on_worst(void);
int session_on_entry(void);
/* What the players share. */
int session_on_shared(void);
int session_on_user(void);
int session_on_user_send(void);
int session_on_user_set(void);
int session_on_user_clear(void);
int session_on_status(void);
int session_on_status_mine(void);
int session_on_status_send(void);
int session_on_status_seen(void);
int session_on_live(void);
int session_on_live_mine(void);
int session_on_live_send(void);
int session_on_score(void);
int session_on_score_mine(void);
int session_on_score_send(void);
int session_on_reset(void);
int session_on_members(void);
int session_on_nth(void);
/* Pages and the song's screen, which count to two. */
int session_on_row(void);
int session_on_met(void);
int session_on_ready(void);
int session_on_watch(void);
int session_on_panel_life(void);
int session_on_panel_line(void);

/* Whether the player is in a room with others, and with how many. Any thread. */
int session_players(void);

#endif
