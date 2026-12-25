/* See page.h: the picker of the app Files. */
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "page.h"
#include <SDL3/SDL.h>

static NSURL *g_url;
static void (*g_chosen)(const char *);

@interface Picker : NSObject <UIDocumentPickerDelegate>
@end
@implementation Picker
- (void)documentPicker:(UIDocumentPickerViewController *)p didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    (void)p;
    pick_done();
    g_url = urls.firstObject;
    [g_url startAccessingSecurityScopedResource];
    /* One that is only in the cloud is fetched first. */
    NSError *bad = nil;
    __block NSURL *at = g_url;
    [[NSFileCoordinator new] coordinateReadingItemAtURL:g_url options:0 error:&bad byAccessor:^(NSURL *now) { at = now; }];
    if (bad) SDL_Log("setup: %s", bad.localizedDescription.UTF8String);
    g_chosen(at.fileSystemRepresentation);
}
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)p { (void)p; g_chosen(NULL); }
@end

void pick_done(void) {
    [g_url stopAccessingSecurityScopedResource];
    g_url = nil;
}

void pick_file(void *window, void (*chosen)(const char *path)) {
    static Picker *delegate;
    if (!delegate) delegate = [Picker new];
    g_chosen = chosen;
    UIWindow *w = (__bridge UIWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
    /* Images have no type that all apps agree on, so everything can be chosen. */
    UIDocumentPickerViewController *p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeItem]];
    p.delegate = delegate;
    p.allowsMultipleSelection = NO;
    [w.rootViewController presentViewController:p animated:YES completion:nil];
}
