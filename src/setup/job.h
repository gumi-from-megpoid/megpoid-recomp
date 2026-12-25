/* The work of setting up, on a thread of its own, one thing at a time: the game out of a disc image, the recompiled
 * code out of that, and the versions for the consoles. */
#ifndef MEGPOID_JOB_H
#define MEGPOID_JOB_H

typedef enum { JOB_DISC, JOB_CODE, JOB_3DS, JOB_PS2, JOBS } job_kind;
typedef enum { JOB_IDLE, JOB_RUNNING, JOB_DONE, JOB_FAILED, JOB_STOPPED } job_state;

/* Where the game is, or is to be: <player's data>/game. */
void job_start_in(const char *data_dir);
const char *job_folder(void);
/* Whether the game is there, and whether this computer can do that work: phones only take the game from the disc. */
int  job_have_game(void);
int  job_have_code(void);
int  job_can(job_kind kind);

/* `path`: the disc image, or the folder a console's version goes in. */
void job_do(job_kind kind, const char *path);
job_state job_now(job_kind *kind, double *part);
/* What went wrong, English and then Japanese after a line break. Of one that has failed. */
const char *job_error(void);
/* Where a console's version was put. */
const char *job_result(void);
void job_stop(void);            /* and back when it has */

#endif
