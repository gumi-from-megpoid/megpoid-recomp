#include "http.h"

#import <Foundation/Foundation.h>
#include <string.h>

/* The player's secret goes to that server and to no other. */
@interface NoOther : NSObject <NSURLSessionTaskDelegate>
@end
@implementation NoOther
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t willPerformHTTPRedirection:(NSHTTPURLResponse *)a newRequest:(NSURLRequest *)r completionHandler:(void (^)(NSURLRequest *))go { go(nil); }
@end

int http_ask(const char *method, const char *url, const char *bearer, const char *body, char *answer, size_t size) {
    *answer = 0;
    @autoreleasepool {
        NSURL *to = [NSURL URLWithString:@(url)];
        if (!to) return 0;
        NSMutableURLRequest *r = [NSMutableURLRequest requestWithURL:to cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:15];
        r.HTTPMethod = @(method);
        [r setValue:@"Megpoid-the-Music/updater" forHTTPHeaderField:@"User-Agent"];
        if (bearer) [r setValue:[@"Bearer " stringByAppendingString:@(bearer)] forHTTPHeaderField:@"Authorization"];
        if (body) { r.HTTPBody = [NSData dataWithBytes:body length:strlen(body)]; [r setValue:@"text/plain; charset=utf-8" forHTTPHeaderField:@"Content-Type"]; }
        NSURLSession *s = [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.ephemeralSessionConfiguration delegate:[NoOther new] delegateQueue:nil];
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        __block int status = 0;
        __block NSData *got = nil;
        [[s dataTaskWithRequest:r completionHandler:^(NSData *d, NSURLResponse *a, NSError *e) {
            if (!e && [a isKindOfClass:NSHTTPURLResponse.class]) { status = (int)((NSHTTPURLResponse *)a).statusCode; got = d; }
            else if (e) fprintf(stderr, "http: %s\n", e.localizedDescription.UTF8String);
            dispatch_semaphore_signal(done);
        }] resume];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        [s finishTasksAndInvalidate];
        const size_t n = got.length < size - 1 ? got.length : size - 1;
        if (n) memcpy(answer, got.bytes, n);
        answer[n] = 0;
        return status;
    }
}

int http_download(const char *url, const char *dest_path, void (*progress)(uint64_t got, uint64_t total)) {
    @autoreleasepool {
        NSURL *to = [NSURL URLWithString:@(url)];
        if (!to || !dest_path) return -1;
        NSMutableURLRequest *r = [NSMutableURLRequest requestWithURL:to cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:60];
        [r setValue:@"Megpoid-the-Music/updater" forHTTPHeaderField:@"User-Agent"];
        NSURLSession *s = [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.ephemeralSessionConfiguration];
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        __block int ok = 0;
        [[s downloadTaskWithRequest:r completionHandler:^(NSURL *tmp, NSURLResponse *a, NSError *e) {
            NSInteger code = [a isKindOfClass:NSHTTPURLResponse.class] ? ((NSHTTPURLResponse *)a).statusCode : 0;
            if (!e && code >= 200 && code < 300 && tmp) {
                NSFileManager *fm = NSFileManager.defaultManager;
                NSURL *dst = [NSURL fileURLWithPath:@(dest_path)];
                [fm removeItemAtURL:dst error:nil];
                ok = [fm moveItemAtURL:tmp toURL:dst error:nil];
                if (ok && progress) {
                    NSDictionary *attr = [fm attributesOfItemAtPath:@(dest_path) error:nil];
                    uint64_t sz = [attr[NSFileSize] unsignedLongLongValue];
                    progress(sz, sz);
                }
            } else if (e) fprintf(stderr, "http_download: %s\n", e.localizedDescription.UTF8String);
            dispatch_semaphore_signal(done);
        }] resume];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        [s finishTasksAndInvalidate];
        return ok ? 0 : -1;
    }
}
