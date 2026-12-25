/* The prompt of osk_ask.h, as a sheet of the window. */
#import <AppKit/AppKit.h>

#include "osk.h"
#include "osk_panel.h"
#include "osk_ask.h"
#include "input.h"
#include "script.h"
#include "text.h"

#include <string.h>

typedef struct { const char *en, *ja; } both;
static osk_question g_ask;

static NSString *say(both b) { return @(text_english() ? b.en : b.ja); }

static int blank(NSString *s) { return ![s stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet].length; }

static NSString *fitted(NSString *s, int limit) {
    uint16_t in[1024], out[OSK_MOST + 1];
    const NSUInteger n = MIN(s.length, sizeof in / sizeof *in);
    [s getCharacters:in range:NSMakeRange(0, n)];
    return [NSString stringWithCharacters:out length:(NSUInteger)osk_fit(in, (int)n, limit, out)];
}

/* SDL makes no Edit menu, which is where a text field gets these from. */
@interface OskField : NSTextField
@end
@implementation OskField
- (BOOL)performKeyEquivalent:(NSEvent *)e {
    const NSEventModifierFlags held = e.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagOption | NSEventModifierFlagControl | NSEventModifierFlagShift);
    NSString *key = e.charactersIgnoringModifiers.lowercaseString;
    SEL what = NULL;
    if (held == NSEventModifierFlagCommand) {
        if ([key isEqual:@"x"]) what = @selector(cut:);
        else if ([key isEqual:@"c"]) what = @selector(copy:);
        else if ([key isEqual:@"v"]) what = @selector(paste:);
        else if ([key isEqual:@"a"]) what = @selector(selectAll:);
        else if ([key isEqual:@"z"]) what = NSSelectorFromString(@"undo:");
    }
    return (what && [NSApp sendAction:what to:nil from:self]) || [super performKeyEquivalent:e];
}
@end

@interface OskPrompt : NSObject <NSTextFieldDelegate>
@property NSAlert *alert;
@property OskField *field;
@property NSTextField *count;
@property int limit;
@property BOOL needed;
@end
@implementation OskPrompt
- (void)refresh {
    NSTextView *editor = (NSTextView *)self.field.currentEditor;
    /* Kana on their way to being kanji are left alone until the player settles on them. */
    if (!editor.hasMarkedText) {
        NSString *is = self.field.stringValue, *fits = fitted(is, self.limit);
        if (![is isEqualToString:fits]) {
            const NSUInteger at = editor ? editor.selectedRange.location : 0;
            self.field.stringValue = fits;
            editor.selectedRange = NSMakeRange(MIN(at, fits.length), 0);
        }
        self.count.stringValue = [NSString stringWithFormat:@"%d / %d", (int)fits.length, self.limit];
        self.alert.buttons[0].enabled = !self.needed || [self text].length;
    }
}
- (NSString *)text {
    NSString *s = fitted(self.field.stringValue, self.limit);
    return blank(s) ? @"" : s;
}
- (void)controlTextDidChange:(NSNotification *)note { (void)note; [self refresh]; }
/* Return and Esc, once the input method has no use for them. */
- (BOOL)control:(NSControl *)control textView:(NSTextView *)editor doCommandBySelector:(SEL)what {
    (void)control; (void)editor;
    const int back = what == @selector(cancelOperation:);
    if (!back && what != @selector(insertNewline:)) return NO;
    [self.alert.buttons[back] performClick:nil];        /* nothing, if it is disabled */
    return YES;
}
@end

static OskPrompt *g_prompt;

static void answer(NSString *s) {
    uint16_t text[OSK_MOST + 1] = { 0 };
    if (s) [s getCharacters:text range:NSMakeRange(0, s.length)];
    osk_answer(s ? text : NULL);
}

static void show(NSWindow *window) {
    NSUInteger n = 0;
    while (g_ask.text[n]) n++;
    NSString *starts = [NSString stringWithCharacters:g_ask.text length:n];
    OskPrompt *p = g_prompt = [OskPrompt new];
    p.limit = g_ask.limit;
    p.needed = g_ask.needed;
    p.alert = [NSAlert new];
    p.alert.messageText = @(g_ask.name) ?: @"";
    p.alert.informativeText = *g_ask.hint ? @(g_ask.hint) : [NSString stringWithFormat:say((both){ "Up to %d characters.", "%d文字まで入力できます。" }), p.limit];
    [p.alert addButtonWithTitle:say((both){ "OK", "決定" })];
    [p.alert addButtonWithTitle:say((both){ "Cancel", "キャンセル" })].keyEquivalent = @"\033";

    NSView *box = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 260, 44)];
    p.field = [[OskField alloc] initWithFrame:NSMakeRect(0, 18, 260, 26)];
    p.field.font = [NSFont systemFontOfSize:15];
    p.field.usesSingleLineMode = YES;
    p.field.cell.scrollable = YES;
    p.field.delegate = p;
    p.field.stringValue = starts;
    p.count = [NSTextField labelWithString:@""];
    p.count.frame = NSMakeRect(0, 0, 260, 15);
    p.count.alignment = NSTextAlignmentRight;
    p.count.font = [NSFont monospacedDigitSystemFontOfSize:11 weight:NSFontWeightRegular];
    p.count.textColor = NSColor.secondaryLabelColor;
    [box addSubview:p.field];
    [box addSubview:p.count];
    p.alert.accessoryView = box;
    [p refresh];
    [p.alert layout];
    p.alert.window.initialFirstResponder = p.field;
    [p.alert beginSheetModalForWindow:window completionHandler:^(NSModalResponse r) {
        /* What is still being composed counts, as it does in any other field. */
        [p.alert.window makeFirstResponder:nil];
        NSString *s = p.text;
        answer(r == NSAlertFirstButtonReturn && (s.length || !p.needed) ? s : nil);
        g_prompt = nil;
    }];
}

static void close_with(NSModalResponse r) {
    NSWindow *sheet = g_prompt.alert.window;
    [sheet.sheetParent endSheet:sheet returnCode:r];
}

void osk_step(void *window, uint32_t pad) {
    static double opened;
    static uint32_t was;
    static const char *typed;   /* by a script, for tests */
    if (!osk_is_open()) { opened = 0; return; }
    @autoreleasepool {
        const double now = NSProcessInfo.processInfo.systemUptime;
        if (!opened) {
            opened = now;
            osk_question_now(&g_ask);
            was = ~0u;          /* the button that opened it is still held */
            typed = script_typed();
            if (window) show((__bridge NSWindow *)window);
        }
        if (typed && now - opened > 1.5) {
            NSString *s = strcmp(typed, SCRIPT_BACK) ? @(typed) : nil;
            typed = NULL;
            if (window) {
                if (s) [(NSTextView *)g_prompt.field.currentEditor insertText:s replacementRange:NSMakeRange(NSNotFound, 0)];
                close_with(s ? NSAlertFirstButtonReturn : NSAlertSecondButtonReturn);
            } else {
                s = s ? fitted(s, g_ask.limit) : nil;
                if (blank(s)) s = s && !g_ask.needed ? @"" : nil;
                answer(s);
            }
        } else if (!window && !typed) answer(nil);      /* there is nobody to type */
        const uint32_t press = pad & ~was;
        was = pad;
        if (!g_prompt) return;
        if (press & input_bit(IN_CIRCLE)) { if (g_prompt.alert.buttons[0].enabled) close_with(NSAlertFirstButtonReturn); }
        else if (press & input_bit(IN_CROSS)) close_with(NSAlertSecondButtonReturn);
    }
}

/* The prompt is a window of the system's: none of this goes through the game's. */
int  osk_event(const union SDL_Event *e) { (void)e; return 0; }
int  osk_mouse(float x, float y, int pressed) { (void)x; (void)y; (void)pressed; return 0; }
void osk_draw(int w, int h) { (void)w; (void)h; }
