/* The keyboard and controllers: which of their buttons is which of the PSP's, and how to name them.
 * On the main thread unless said otherwise. */
#ifndef MEGPOID_INPUT_H
#define MEGPOID_INPUT_H

#include <stdint.h>

/* The PSP's buttons, in the order the settings list them. */
typedef enum {
    IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT, IN_CIRCLE, IN_CROSS, IN_SQUARE, IN_TRIANGLE, IN_L, IN_R, IN_START, IN_SELECT,
    IN_COUNT
} input_button;

/* Of a touchscreen the rest knows nothing: its buttons are the PSP's own. */
typedef enum { KIND_PLAYSTATION, KIND_XBOX, KIND_NINTENDO, KIND_KEYBOARD, KIND_TOUCH } input_kind_t;

typedef enum { SIGN_TEXT, SIGN_UP, SIGN_DOWN, SIGN_LEFT, SIGN_RIGHT, SIGN_CIRCLE, SIGN_CROSS, SIGN_SQUARE, SIGN_TRIANGLE } input_symbol;
/* What to draw for a button: a symbol, or a few letters. */
typedef struct { input_symbol symbol; char text[12]; } input_sign;

union SDL_Event;

void input_start(void);
void input_event(const union SDL_Event *e);
/* What is held, as SceCtrlData has it. */
uint32_t input_held(uint8_t *stick_x, uint8_t *stick_y);
/* For the settings menu, whatever the bindings: the pad and arrow keys, the lower and right button,
 * Enter and Escape, as IN_UP.. IN_CIRCLE (yes) and IN_CROSS (no) of SceCtrlData. */
uint32_t input_held_plain(void);
/* The same as input_held, of the controllers alone. */
uint32_t input_held_pad(void);
/* Escape is held, and is none of the PSP's buttons. */
int  input_escape(void);
/* A bit of SceCtrlData. */
uint32_t input_bit(input_button b);
/* The buttons held now are not seen until they are let go of. */
void input_let_go(void);

/* The device in use, or the one chosen in the settings. Any thread. */
input_kind_t input_kind(void);
/* What the player presses on it for a button of the PSP's. Any thread. */
input_sign input_sign_of(input_button b);
/* Changes whenever an answer of those two may. Any thread. */
unsigned input_changes(void);
/* A finger is on the screen; whether that was used last; and what its buttons say. */
void input_touched(void);
int  input_touching(void);
input_sign input_sign_touch(input_button b);
/* The controller's own name, or "" with none. */
const char *input_pad_name(void);
input_kind_t input_pad_kind(void);

/* For the settings menu: a binding of the keyboard (pad = 0) or controllers (1). */
input_sign input_binding(input_button b, int pad);
/* The next key or button pressed becomes that binding; the one it had goes to whoever had this. */
void input_capture(input_button b, int pad);
int  input_capturing(void);
void input_capture_stop(void);
void input_reset(void);

#endif
