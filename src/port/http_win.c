#include "http.h"

#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <string.h>

enum { WAIT_MS = 15000, URL = 1024 };

static int wide(const char *s, wchar_t *out, int size) { return MultiByteToWideChar(CP_UTF8, 0, s, -1, out, size) > 0; }

static int asked(HINTERNET c, const URL_COMPONENTS *u, const wchar_t *method, const char *bearer, const char *body, char *answer, size_t size) {
    wchar_t head[256];
    int status = 0;
    DWORD n = sizeof status;
    HINTERNET r = WinHttpOpenRequest(c, method, u->lpszUrlPath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, u->nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!r) return 0;
    /* The player's secret goes to that server and to no other. */
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(r, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
    if (bearer) {
        wchar_t w[128];
        if (wide(bearer, w, 128)) { _snwprintf(head, 255, L"Authorization: Bearer %ls", w); head[255] = 0; WinHttpAddRequestHeaders(r, head, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD); }
    }
    if (body) WinHttpAddRequestHeaders(r, L"Content-Type: text/plain; charset=utf-8", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
    const DWORD length = body ? (DWORD)strlen(body) : 0;
    if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, (void *)body, length, length, 0) && WinHttpReceiveResponse(r, NULL)
        && WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &n, WINHTTP_NO_HEADER_INDEX)) {
        size_t have = 0;
        while (have < size - 1 && WinHttpReadData(r, answer + have, (DWORD)(size - 1 - have), &n) && n) have += n;
        answer[have] = 0;
    } else { fprintf(stderr, "http: error %lu\n", GetLastError()); status = 0; }
    WinHttpCloseHandle(r);
    return status;
}

int http_ask(const char *method, const char *url, const char *bearer, const char *body, char *answer, size_t size) {
    wchar_t to[URL], how[16], host[256], path[URL];
    URL_COMPONENTS u = { .dwStructSize = sizeof u, .lpszHostName = host, .dwHostNameLength = 256, .lpszUrlPath = path, .dwUrlPathLength = URL };
    int status = 0;
    *answer = 0;
    if (!wide(url, to, URL) || !wide(method, how, 16) || !WinHttpCrackUrl(to, 0, 0, &u)) return 0;
    HINTERNET s = WinHttpOpen(L"megpoid", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return 0;
    WinHttpSetTimeouts(s, WAIT_MS, WAIT_MS, WAIT_MS, WAIT_MS);
    HINTERNET c = WinHttpConnect(s, host, u.nPort, 0);
    if (c) { status = asked(c, &u, how, bearer, body, answer, size); WinHttpCloseHandle(c); }
    WinHttpCloseHandle(s);
    return status;
}
