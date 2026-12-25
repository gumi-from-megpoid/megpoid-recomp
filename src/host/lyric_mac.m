/* See lyric_latin.h: by the dictionary macOS has. */
#import <Foundation/Foundation.h>

#include "lyric_latin.h"
#include "../port/port.h"

static int one_of(NSString *s, NSSet *__strong *set, const char *words) {
    if (!*set) *set = [NSSet setWithArray:[@(words) componentsSeparatedByString:@" "]];
    return [*set containsObject:s];
}

/* Whether a word belongs to the one before it. */
static int is_ending(NSString *s, NSString *before) {
    static NSSet *particles, *voiced, *endings;
    if (!before.length || one_of(before, &particles, "は が を に で と も の か や よ ね な ぞ さ へ じゃ やら から まで だけ って こそ さえ なら でも には とも ねえ ああ もう")) return 0;
    int kanji = 0;
    for (NSUInteger i = 0; i < before.length; i++) { const unichar c = [before characterAtIndex:i]; kanji |= c >= 0x4E00 && c < 0xA000; }
    const unichar last = [before characterAtIndex:before.length - 1];
    if (one_of(s, &voiced, "で だ だら でる でた でく")) return before.length > 1 && (kanji || before.length > 2) && last == 0x3093;   /* n */
    return one_of(s, &endings, "て た だっ たい たく たら たり ちゃ ちゃう ちゃっ ちまっ ない なく なかっ なけれ なきゃ ます まし ませ ましょ ん れ れる られ られる れれ せ せる させ させる"
                               " う ば ず ぬ さん ちゃん くん さま ら たち てる てい てく とく どく たかっ てたら てた そう");
}

static NSString *plain_letters(NSString *s) {
    static const char *const SWAP[][2] = { { "tch", "cch" }, { "ā", "aa" }, { "ū", "uu" }, { "ē", "ee" }, { "ō", "ou" }, { "ī", "ii" }, { "â", "aa" }, { "û", "uu" }, { "ê", "ee" }, { "ô", "ou" }, { "î", "ii" } };
    NSMutableString *o = [s.lowercaseString mutableCopy];
    for (size_t i = 0; i < sizeof SWAP / sizeof *SWAP; i++)
        [o replaceOccurrencesOfString:@(SWAP[i][0]) withString:@(SWAP[i][1]) options:0 range:NSMakeRange(0, o.length)];
    return o;
}

static NSString *romaji(NSString *s) {
    static NSDictionary *read;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ read = @{ @"は": @"wa", @"へ": @"e", @"を": @"o", @"私": @"watashi", @"ヘ": @"e", @"…": @"...", @"！": @"!", @"？": @"?", @"、": @",", @"。": @".",
                                      @"「": @"\"", @"」": @"\"", @"『": @"\"", @"』": @"\"", @"（": @"(", @"）": @")", @"〜": @"~", @"～": @"~", @"，": @",", @"．": @".", @"・": @" ", @"’": @"'", @"＆": @"&" }; });
    CFLocaleRef ja = CFLocaleCreate(NULL, CFSTR("ja"));
    CFStringTokenizerRef t = CFStringTokenizerCreate(NULL, (__bridge CFStringRef)s, CFRangeMake(0, (CFIndex)s.length), kCFStringTokenizerUnitWordBoundary, ja);
    CFRelease(ja);
    NSMutableString *out = [NSMutableString new];
    NSString *before = nil;                 /* the word before, if this one stands right after it */
    int doubled = 0;                        /* that ended in a small tsu */
    int opened = 0, honoured = 0;           /* after a bracket; after the o- of politeness */
    while (t && CFStringTokenizerAdvanceToNextToken(t)) {
        const CFRange r = CFStringTokenizerGetCurrentTokenRange(t);
        NSString *w = [s substringWithRange:NSMakeRange((NSUInteger)r.location, (NSUInteger)r.length)];
        if (![w stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet].length) { before = nil; doubled = honoured = 0; continue; }
        const unichar first = [w characterAtIndex:0];
        const int half = [w canBeConvertedToEncoding:NSASCIIStringEncoding], mark = !half && ![NSCharacterSet.letterCharacterSet characterIsMember:first];
        NSString *x = half ? w : read[w];
        if (!x) {
            x = CFBridgingRelease(CFStringTokenizerCopyCurrentTokenAttribute(t, kCFStringTokenizerAttributeLatinTranscription));
            if (mark || !x.length) x = w; else x = plain_letters(x);
        }
        const int sign = [x rangeOfCharacterFromSet:NSCharacterSet.alphanumericCharacterSet].location == NSNotFound;
        const int opens = [w isEqual:@"「"] || [w isEqual:@"『"] || [w isEqual:@"（"] || [w isEqual:@"("];
        if (doubled && !sign && !half) x = [[x hasPrefix:@"ch"] ? @"t" : [x substringToIndex:1] stringByAppendingString:x];
        const int joins = doubled || (sign && !opens) || (before && (honoured || is_ending(w, before))) || opened;
        if (out.length && !joins) [out appendString:@" "];
        opened = opens;
        honoured = [w isEqual:@"お"] && !joins;
        doubled = !half && [x hasSuffix:@"~tsu"];
        if (doubled) x = [x substringToIndex:x.length - 4];
        [out appendString:x];
        /* An ending can have endings of its own. */
        before = sign ? nil : joins && before ? [before stringByAppendingString:w] : w;
    }
    if (t) CFRelease(t);
    [out replaceOccurrencesOfString:@"~tsu" withString:@"" options:0 range:NSMakeRange(0, out.length)];
    /* What the dictionary gets wrong in these songs. */
    static const char *const RIGHT_ONE[][2] = { { "itsu no aida ni", "itsu no ma ni" }, { "ichi ho", "ippo" }, { "ichi ban chuu", "hitobanjuu" }, { "jiten sha", "jitensha" },
        { "you hi", "youbi" }, { "n'n", "nn" }, { "wa taiko", "wadaiko" }, { "nan kai", "nankai" }, { "ni do to", "nido to" }, { "no nakade", "no naka de" }, { "bouken sha", "boukensha" }, { "hito tsu", "hitotsu" }, { "moku teki", "mokuteki" }, { "de mo", "demo" }, { "sa se", "sase" } };
    for (size_t i = 0; i < sizeof RIGHT_ONE / sizeof *RIGHT_ONE; i++)
        [out replaceOccurrencesOfString:@(RIGHT_ONE[i][0]) withString:@(RIGHT_ONE[i][1]) options:NSCaseInsensitiveSearch range:NSMakeRange(0, out.length)];
    if (out.length && [out characterAtIndex:0] < 128)
        [out replaceCharactersInRange:NSMakeRange(0, 1) withString:[out substringToIndex:1].uppercaseString];
    return out;
}

char *lyric_latin(const char *japanese) {
    @autoreleasepool { return str("%s", romaji(@(japanese) ?: @"").UTF8String); }
}
