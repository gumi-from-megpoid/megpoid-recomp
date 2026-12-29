/* Saving and loading: the PSP's system asked and told the player, which is done here. */
#ifndef MEGPOID_SAVE_H
#define MEGPOID_SAVE_H

/* Before the game starts. */
void save_start(void);

/* Hooks, see tools/fix_generated.py: Save and Load are chosen on their page. */
int save_on_save(void);
int save_on_load(void);

/* Triggers a silent autosave via the game's native save state machine. */
void save_autosave(void);

#endif
