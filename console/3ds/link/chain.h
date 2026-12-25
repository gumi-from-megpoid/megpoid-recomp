/* Has the Homebrew Launcher's loader (Luma3DS) start another program after this one ends. */
#ifndef MEGPOID_CHAIN_H
#define MEGPOID_CHAIN_H
#include <3ds.h>
#include <string.h>
#define AGENT "/3ds/megpoid-link.3dsx"
static Result chain_to(const char *path, const char *argument) {        /* a path from the card's root */
    static u32 arg[0x400 / 4];
    Handle h;
    Result r = svcConnectToPort(&h, "hb:ldr");
    if (R_FAILED(r)) return r;
    u32 *c = getThreadCommandBuffer();
    c[0] = IPC_MakeHeader(2, 0, 2);
    c[1] = IPC_Desc_StaticBuffer(strlen(path) + 1, 0);
    c[2] = (u32)path;
    if (R_SUCCEEDED(r = svcSendSyncRequest(h))) r = (Result)c[1];
    memset(arg, 0, sizeof arg);
    char *to = (char *)(arg + 1);
    strcpy(to, "sdmc:"); strcat(to, path);
    arg[0] = 1;
    if (argument) { strcpy(to + strlen(to) + 1, argument); arg[0] = 2; }
    c = getThreadCommandBuffer();
    c[0] = IPC_MakeHeader(3, 0, 2);
    c[1] = IPC_Desc_StaticBuffer(sizeof arg, 1);
    c[2] = (u32)arg;
    if (R_SUCCEEDED(r)) { r = svcSendSyncRequest(h); if (R_SUCCEEDED(r)) r = (Result)c[1]; }
    svcCloseHandle(h);
    if (R_SUCCEEDED(r)) aptSetChainloaderToSelf();
    return r;
}
#endif
