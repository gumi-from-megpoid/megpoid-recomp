/* What the host asks of the system it runs on, where systems differ. */
#ifndef MEGPOID_PORT_H
#define MEGPOID_PORT_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

/* A phone or tablet: the game has the whole screen, and buttons on it to touch. */
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
#define PORT_PHONE 1
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
#define PORT_IOS 1
#endif

/* ---- strings: UTF-8, all of them ---- */

/* Strings made by str() and the functions below live until the pool they were made in is left. Each
 * thread has pools of its own. */
void *pool_in(void);
void  pool_out(void *pool);
char *str(const char *format, ...) __attribute__((format(printf, 1, 2)));
char *str_part(const char *s, size_t bytes);
char *str_trim(const char *s);                  /* without white space at either end */
char *str_lower(const char *s);                 /* of ASCII */
/* The next piece of *s up to one of `ends`, and *s after it; NULL at the end. An empty piece is one, too. */
char *str_cut(const char **s, const char *ends);
/* The letter at *s, and *s after it. 0 at the end; what is no UTF-8 is U+FFFD. */
uint32_t str_letter(const char **s);
int   str_put(uint32_t letter, char out[5]);    /* gives back how many bytes */

/* Shift-JIS as Microsoft has it (code page 932), which is the game's. */
char *str_from_sjis(const char *s, size_t bytes);
char *str_to_sjis(const char *s);               /* '?' for what it has not */
int   sjis_of(uint32_t letter);                 /* one or two bytes as a number, -1 if it has none */
uint32_t sjis_letter(int code);                 /* 0 if there is none */

/* ---- time ---- */

double now_seconds(void);                       /* always forwards, and the same for every program on this computer */
void   sleep_seconds(double s);

/* ---- threads ---- */

typedef struct crew crew;                       /* threads that do jobs in the order they come */
typedef struct tally tally;                     /* counts jobs that are not done yet */
crew  *crew_new(const char *name, int threads); /* 0 threads: as many as the processor has */
tally *tally_new(void);
void   crew_do(crew *c, tally *t, void (*job)(void *), void *arg);      /* the tally may be NULL */
int    tally_wait(tally *t, double seconds);    /* 0 if all are done; negative seconds: however long it takes */
/* job(arg, 0) to job(arg, n - 1), on all of the processor, and back when all are done. */
void   share_out(int n, void (*job)(void *, int), void *arg);
int    processors(void);
void   thread_urgent(const char *name);         /* this one draws, or answers others: wake it on time */
void   thread_punctual(void);                    /* this one sleeps until a moment that counts, again and again */

/* ---- files ---- */

int   make_dir(const char *path);
/* A copy that takes no room where the file system can do that. 0 if it worked. */
int   copy_file(const char *from, const char *to);
/* Moves `from` over `to`, replacing `to` atomically on POSIX and Windows. 0 if it worked. */
int   replace_file(const char *from, const char *to);
/* `to` stands for `from`: a link, or a copy where there are none. */
int   link_file(const char *from, const char *to);
int   full_path(const char *path, char *out, size_t size);              /* 0 if it exists */
char *read_file(const char *path, size_t *bytes);                       /* with a 0 after it, to be freed */
/* Where this program's own files are: fonts, and in a bundle the game. */
const char *port_resources(void);
/* Where the player's are, unless told otherwise. */
const char *port_data_dir(void);

/* The program's own file. 1 if it is known. */
int port_program(char *out, size_t size);

void random_bytes(void *to, size_t n);

#ifdef _WIN32
char *strcasestr(const char *s, const char *what);
int   asprintf(char **out, const char *format, ...);
int   setenv(const char *name, const char *value, int over);
struct tm;
struct tm *localtime_r(const long long *t, struct tm *out);
struct tm *gmtime_r(const long long *t, struct tm *out);
void *memmem(const void *in, size_t n, const void *what, size_t k);
#endif

#endif
