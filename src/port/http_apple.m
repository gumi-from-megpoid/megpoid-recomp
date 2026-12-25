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
        [r setValue:@"megpoid" forHTTPHeaderField:@"User-Agent"];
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
