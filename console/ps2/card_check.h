/* For tests/pcsx2.sh CHECK: what the saves ask of the memory card, each with what a computer would answer. */
static void card_check(void) {
    static char m[200], buf[70000], back[70000];
    struct stat st;
    int bad = 0;
    FILE *f, *out = fopen("host:card.txt", "w");
    #define SEE(what, is, want) do { const long v = (long)(is); const int ok = v == (long)(want); bad += !ok; const uint32_t ms = (uint32_t)((plat_us() - t0) / 1000); \
        snprintf(m, sizeof m, "%s %-34s %ld (want %ld), %u ms\n", ok ? "ok " : "BAD", what, v, (long)(want), (unsigned)ms); printf("%s", m); if (out) fputs(m, out); t0 = plat_us(); } while (0)
    uint64_t t0 = plat_us();
    for (int i = 0; i < (int)sizeof buf; i++) buf[i] = (char)(i * 7 + (i >> 8));
    #define A "mc0:/MEGP-39010CHECK"
    #define D A "/ms/PSP/SAVEDATA/ULJM06226DATA00"
    SEE("stat of a folder not there", stat(A, &st), -1);
    SEE("stat below a folder not there", stat(D, &st), -1);
    DIR *d = opendir(A); SEE("opendir of one not there", d != NULL, 0); if (d) closedir(d);
    SEE("opening a file not there", fopen(A "/x", "rb") != NULL, 0);
    SEE("mkdir", mkdir(A, 0777), 0);
    SEE("mkdir again", mkdir(A, 0777), -1);
    mkdir(A "/ms", 0777); mkdir(A "/ms/PSP", 0777); mkdir(A "/ms/PSP/SAVEDATA", 0777);
    SEE("mkdir of the fifth", mkdir(D, 0777), 0);
    SEE("stat of a folder", stat(D, &st), 0); SEE("is a folder", (st.st_mode & S_IFMT) == S_IFDIR, 1);
    SEE("stat of a file not there", stat(D "/MIGU.BIN", &st), -1);
    f = fopen(D "/MIGU.BIN.tmp", "wb"); SEE("a new file", f != NULL, 1);
    if (f) { SEE("writing 60000", fwrite(buf, 1, 60000, f), 60000); SEE("closing", fclose(f), 0); }
    SEE("stat of it", stat(D "/MIGU.BIN.tmp", &st), 0); SEE("is a file", (st.st_mode & S_IFMT) == S_IFREG, 1); SEE("its size", st.st_size, 60000); SEE("its year is one", st.st_mtime > 1500000000, 1);
    SEE("removing what is not there", remove(D "/MIGU.BIN"), -1);
    SEE("rename", rename(D "/MIGU.BIN.tmp", D "/MIGU.BIN"), 0);
    SEE("the old name is gone", stat(D "/MIGU.BIN.tmp", &st), -1);
    f = fopen(D "/MIGU.BIN", "rb"); SEE("open under the new", f != NULL, 1);
    if (f) { SEE("reading", fread(back, 1, sizeof back, f), 60000); SEE("the same", memcmp(buf, back, 60000), 0); fclose(f); }
    f = fopen(D "/SFO.BIN", "wb"); if (f) { fwrite(buf, 1, 1284, f); fclose(f); }
    f = fopen(D "/SFO.BIN", "r+b"); SEE("open to change", f != NULL, 1); if (f) { fseek(f, 0, SEEK_END); SEE("its end", ftell(f), 1284); fclose(f); }
    int n = 0; struct dirent *e;
    d = opendir(D); SEE("opendir", d != NULL, 1);
    if (d) { while ((e = readdir(d)) && n < 20) if (e->d_name[0] != '.') { n++; printf("  has %s\n", e->d_name); } closedir(d); }
    SEE("files in it", n, 2);
    SEE("rmdir of a full one", rmdir(D), -1);
    SEE("remove", remove(D "/MIGU.BIN"), 0); remove(D "/SFO.BIN");
    SEE("rmdir", rmdir(D), 0); SEE("is it gone", stat(D, &st), -1);
    rmdir(A "/ms/PSP/SAVEDATA"); rmdir(A "/ms/PSP"); rmdir(A "/ms"); SEE("the first too", rmdir(A), 0);
    #undef A
    #undef D
    snprintf(m, sizeof m, "%d bad\n", bad); printf("%s", m); if (out) { fputs(m, out); fclose(out); }
}
