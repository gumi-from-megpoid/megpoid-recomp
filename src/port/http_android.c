/* Android has HTTPS in Java only: Game.http. */
#include "http.h"

#include <SDL3/SDL_system.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int http_ask(const char *method, const char *url, const char *bearer, const char *body, char *answer, size_t size) {
    JNIEnv *e = SDL_GetAndroidJNIEnv();
    int status = 0;
    *answer = 0;
    if (!e || (*e)->PushLocalFrame(e, 16) != 0) return 0;
    jobject game = SDL_GetAndroidActivity();
    jclass c = game ? (*e)->GetObjectClass(e, game) : NULL;
    jmethodID m = c ? (*e)->GetStaticMethodID(e, c, "http", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[BI)[B") : NULL;
    if (m) {
        const jsize n = body ? (jsize)strlen(body) : 0;
        jbyteArray sent = body ? (*e)->NewByteArray(e, n) : NULL;
        if (sent) (*e)->SetByteArrayRegion(e, sent, 0, n, (const jbyte *)body);
        jbyteArray got = (*e)->CallStaticObjectMethod(e, c, m, (*e)->NewStringUTF(e, method), (*e)->NewStringUTF(e, url), bearer ? (*e)->NewStringUTF(e, bearer) : NULL, sent, (jint)(size - 1));
        /* Three digits of the status, and the answer. */
        if (!(*e)->ExceptionCheck(e) && got) {
            char digits[4] = "";
            const jsize all = (*e)->GetArrayLength(e, got);
            if (all >= 3) {
                (*e)->GetByteArrayRegion(e, got, 0, 3, (jbyte *)digits);
                status = atoi(digits);
                (*e)->GetByteArrayRegion(e, got, 3, all - 3, (jbyte *)answer);
                answer[all - 3] = 0;
            }
        }
    }
    if ((*e)->ExceptionCheck(e)) { (*e)->ExceptionClear(e); fprintf(stderr, "http: Java failed\n"); }
    if (game) (*e)->DeleteLocalRef(e, game);
    (*e)->PopLocalFrame(e, NULL);
    return status;
}

int http_download(const char *url, const char *dest_path, void (*progress)(uint64_t got, uint64_t total)) {
    (void)url; (void)dest_path; (void)progress;
    return -1; /* Android opens the release APK/page URL in the browser/system installer */
}
