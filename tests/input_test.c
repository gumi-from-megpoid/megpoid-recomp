/* Controllers made up by SDL: which kind each is, what its buttons are called, remapping, and that the
 * choice is kept. input_test <empty folder> */
#include "../src/host/input.h"
#include "../src/host/settings.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { printf("input: FAILED at line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static int menu;
static void events(void) { SDL_Event e; SDL_UpdateJoysticks(); while (SDL_PollEvent(&e)) menu += input_event(&e); }
static uint32_t held(void) { uint8_t x = 128, y = 128; return input_held(&x, &y); }
static int says(input_button b, const char *text) { const input_sign s = input_sign_of(b); return s.symbol == SIGN_TEXT && !strcmp(s.text, text); }

static SDL_Joystick *plug(uint16_t vendor, uint16_t product) {
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.vendor_id = vendor;
    d.product_id = product;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = "Made up";
    SDL_Joystick *j = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&d));
    if (!j) return NULL;
    /* Triggers rest at the low end of their axis. */
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    events();
    return j;
}
static void push(SDL_Joystick *j, int b, bool down) { SDL_SetJoystickVirtualButton(j, b, down); events(); }
static void key(SDL_Scancode c) { SDL_Event e = { .type = SDL_EVENT_KEY_DOWN }; e.key.scancode = c; menu += input_event(&e); }

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD));
    settings_start(argv[1]);
    input_start();
    events();
    if (*input_pad_name()) { printf("input: skipped: unplug the controller first\n"); return 0; }
    CHECK(input_kind() == KIND_KEYBOARD && says(IN_CIRCLE, "X"));

    SDL_Joystick *xbox = plug(0x045E, 0x0B12), *sony = plug(0x054C, 0x0CE6), *pro = plug(0x057E, 0x2009);
    CHECK(xbox && sony && pro);
    push(xbox, SDL_GAMEPAD_BUTTON_EAST, true);
    CHECK(input_kind() == KIND_XBOX && says(IN_CIRCLE, "B") && says(IN_L, "LB") && held() == input_bit(IN_CIRCLE));
    push(xbox, SDL_GAMEPAD_BUTTON_EAST, false);
    CHECK(!held());
    push(sony, SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(input_kind() == KIND_PLAYSTATION && input_sign_of(IN_CIRCLE).symbol == SIGN_CIRCLE && held() == input_bit(IN_CROSS));
    push(sony, SDL_GAMEPAD_BUTTON_SOUTH, false);
    push(pro, SDL_GAMEPAD_BUTTON_EAST, true);
    CHECK(input_kind() == KIND_NINTENDO && says(IN_CIRCLE, "A") && says(IN_CROSS, "B") && held() == input_bit(IN_CIRCLE));
    push(pro, SDL_GAMEPAD_BUTTON_EAST, false);
    key(SDL_SCANCODE_P);
    CHECK(input_kind() == KIND_KEYBOARD && !menu);

    /* A key already in use swaps places with the old one. */
    input_capture(IN_CIRCLE, 0);
    key(SDL_SCANCODE_Z);
    CHECK(!input_capturing() && says(IN_CIRCLE, "Z") && says(IN_CROSS, "X"));
    /* A controller's trigger, which must be let go of before it counts. */
    input_capture(IN_L, 1);
    key(SDL_SCANCODE_P);
    CHECK(input_capturing());
    SDL_SetJoystickVirtualAxis(xbox, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MAX);
    events();
    CHECK(!input_capturing() && says(IN_L, "LT") && !held());
    SDL_SetJoystickVirtualAxis(xbox, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    events();
    CHECK(!held());
    SDL_SetJoystickVirtualAxis(xbox, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MAX);
    events();
    CHECK(held() == input_bit(IN_L));
    SDL_SetJoystickVirtualAxis(xbox, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    /* Escape gives up on a controller's button. */
    input_capture(IN_R, 1);
    key(SDL_SCANCODE_ESCAPE);
    CHECK(!input_capturing() && !menu);
    key(SDL_SCANCODE_ESCAPE);
    CHECK(menu == 1);
    push(xbox, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
    CHECK(menu == 2);
    push(xbox, SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);

    /* As if started again. */
    settings_start(argv[1]);
    input_start();
    CHECK(says(IN_L, "LT") && says(IN_R, "RB"));
    settings_set(SET_ICONS, 1 + KIND_PLAYSTATION);
    CHECK(input_sign_of(IN_CIRCLE).symbol == SIGN_CIRCLE && says(IN_L, "L2"));
    settings_set(SET_ICONS, 0);
    input_reset();
    CHECK(says(IN_L, "LB"));

    /* The last one unplugged leaves the keyboard. */
    SDL_Joystick *all[] = { xbox, sony, pro };
    for (int i = 0; i < 3; i++) { SDL_DetachVirtualJoystick(SDL_GetJoystickID(all[i])); events(); }
    CHECK(input_kind() == KIND_KEYBOARD && says(IN_CIRCLE, "X") && !*input_pad_name());
    printf("input: passed\n");
    return 0;
}
