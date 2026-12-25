/* The library's own piece: which kit made it; and on Windows, where it is linked to nothing but the program, the few
 * functions a compiler takes for granted. */
#include <stddef.h>

#ifdef _WIN32
#define OUT __declspec(dllexport)
#else
#define OUT __attribute__((visibility("default")))
#endif
OUT extern const char megpoid_kit[];
const char megpoid_kit[] = MEGPOID_KIT;

#ifdef _WIN32
int _fltused = 1;
int DllMainCRTStartup(void *a, unsigned long b, void *c) { (void)a; (void)b; (void)c; return 1; }

__attribute__((no_builtin)) void *memcpy(void *to, const void *from, size_t n) {
    for (size_t i = 0; i < n; i++) ((volatile char *)to)[i] = ((const char *)from)[i];
    return to;
}
__attribute__((no_builtin)) void *memset(void *to, int c, size_t n) {
    for (size_t i = 0; i < n; i++) ((volatile char *)to)[i] = (char)c;
    return to;
}
#endif

/* Not every C library has it. From 2^23 up a float has no fraction, and an int holds every one below that. */
#ifdef _WIN32
#define PRIVATE
#else
#define PRIVATE __attribute__((visibility("hidden")))
#endif
static int whole(float x) { return !(x > -8388608.0f && x < 8388608.0f); }
static float down(float x) { if (whole(x)) return x; const float t = (float)(int)x; return t > x ? t - 1 : t; }
PRIVATE float roundevenf(float x) {
    if (whole(x)) return x;
    const float low = down(x), part = x - low;
    return part > 0.5f || (part == 0.5f && ((int)low & 1)) ? low + 1 : low;
}
#ifdef _WIN32
float floorf(float x) { return down(x); }
float ceilf(float x) { return -down(-x); }
#endif
