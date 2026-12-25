/* Where the host looks at what the game does: the routine's address, and what is called first. If that gives 1, the
 * routine itself is left out. tools/fix_generated.py says what they are, src/setup/fix.c puts them into the C, and
 * interp.c follows them. */
#define HOOKS(X) \
    X(0x08AEC824, text_on_print) X(0x08AEC984, text_on_print) X(0x08AEC718, text_on_measure) \
    X(0x08AEDC38, text_on_clear) X(0x08AEC24C, text_on_destroy) X(0x08AEE0B8, text_on_upload) \
    X(0x08925D64, text_on_pictured) X(0x0899A44C, state_on_song) X(0x089F1294, mods_on_load) \
    X(0x08B146B8, page_on_load) X(0x08AE9AA0, stage_on_frame) X(0x08810CB0, unlock_on_load) \
    X(0x08812C30, unlock_on_load) X(0x08A31BD4, unlock_on_load) X(0x08A31EF4, unlock_on_save) \
    X(0x08A30908, unlock_on_saved) X(0x08A31510, osk_on_poll) X(0x0887C8F8, save_on_save) \
    X(0x0887C928, save_on_load) X(0x0884F428, list_on_load) X(0x08AAE454, list_on_page) \
    X(0x08A56E5C, list_on_picture) X(0x08A37388, session_on_open) X(0x08A36110, session_on_close) \
    X(0x08A36428, session_on_create) X(0x08A36820, session_on_find) X(0x08A36B3C, session_on_join) \
    X(0x08A36BDC, session_on_leave) X(0x08A36804, session_on_shut) X(0x08A38F38, session_on_update) \
    X(0x08ABC228, session_on_dialog) X(0x08ABBFB0, session_on_switch) X(0x08ABABEC, session_on_active) \
    X(0x08ABAC0C, session_on_active) X(0x08ABACF8, session_on_time) X(0x08ABAF94, session_on_me) \
    X(0x08ABAFD0, session_on_host) X(0x08ABB00C, session_on_there) X(0x08ABB058, session_on_here) \
    X(0x08ABB0A8, session_on_count) X(0x08ABB0E4, session_on_get) X(0x08ABB284, session_on_set) \
    X(0x08ABBD54, session_on_quit) X(0x08ABBE28, session_on_quality) X(0x08ABBEF0, session_on_worst) \
    X(0x08ABACC0, session_on_entry) X(0x08A37094, session_on_shared) X(0x08A3981C, session_on_user) \
    X(0x08A39838, session_on_user_send) X(0x08A39898, session_on_user_set) X(0x08A39928, session_on_user_clear) \
    X(0x08A39B20, session_on_status) X(0x08A39B30, session_on_status_mine) X(0x08A39B84, session_on_status_send) \
    X(0x08A39BC4, session_on_status_seen) X(0x08A39C04, session_on_live) X(0x08A39C14, session_on_live_mine) \
    X(0x08A39C28, session_on_live_send) X(0x08A39C44, session_on_score) X(0x08A39C5C, session_on_score_mine) \
    X(0x08A39C78, session_on_score_send) X(0x08A3930C, session_on_reset) X(0x08A39370, session_on_members) \
    X(0x08A393A0, session_on_nth) X(0x088DA9F0, session_on_row) X(0x088DB2E4, session_on_met) \
    X(0x088681AC, session_on_ready) X(0x0899E898, session_on_watch) X(0x089A07E8, session_on_panel_line) \
    X(0x089A0870, session_on_panel_life) X(0x0888A7CC, home_on_select) X(0x0888A118, stage_on_menu) \
    X(0x088BCDEC, stage_on_list) X(0x0899CF80, stage_on_song) X(0x0899CA58, stage_on_pause) \
    X(0x08A3A8CC, stage_on_life) X(0x08997AB4, stage_on_lanes) X(0x08A3CF7C, notes_on_layout) \
    X(0x08998808, notes_on_place) X(0x08998EDC, notes_on_tail) X(0x08998A10, notes_on_line)
