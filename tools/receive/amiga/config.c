/* The folder setting: ENV:webadf/ReceiveDir (this boot), ENVARC:webadf/ReceiveDir (kept); the board key likewise in
   webadf/BoardKey. Plain files, so it works on V37, where SetVar's GVF_SAVE_VAR does not exist. */
#include <string.h>
#include <proto/dos.h>
#include "config.h"

static int read_file(const char *name, char *dir, unsigned cap) {
    BPTR f = Open((STRPTR)name, MODE_OLDFILE);
    LONG n;
    if (!f) return 0;
    n = Read(f, dir, (LONG)cap - 1);
    Close(f);
    if (n <= 0) return 0;
    dir[n] = 0;
    while (n > 0 && (dir[n - 1] == '\n' || dir[n - 1] == '\r' || dir[n - 1] == ' ')) dir[--n] = 0;
    return n > 0;
}
void cfg_load(char *dir, unsigned cap) {
    if (read_file("ENV:webadf/ReceiveDir", dir, cap)) return;
    if (read_file("ENVARC:webadf/ReceiveDir", dir, cap)) return;
    strncpy(dir, "RAM:", cap);
}
static int write_one(const char *base, const char *file, const char *text) {
    char p[64]; BPTR l, f; LONG n = (LONG)strlen(text), w;
    strcpy(p, base); strcat(p, "webadf");
    l = CreateDir((STRPTR)p);
    if (l) UnLock(l);
    strcat(p, "/"); strcat(p, file);
    f = Open((STRPTR)p, MODE_NEWFILE);
    if (!f) return -1;
    w = Write(f, (APTR)text, n);
    Close(f);
    return w == n ? 0 : -1;
}
int cfg_save(const char *dir) {
    write_one("ENV:", "ReceiveDir", dir);
    return write_one("ENVARC:", "ReceiveDir", dir);
}
/* The trusted boards' keys (spec 2026-10-18 §6; several from 2.15, romnet spec phase 5): webadf/BoardKeys, newest
   first, space-separated; webadf/BoardKey keeps the newest alone, which is all a Transfer before 2.15 reads (it then
   trusts that one board, never a stranger). A 2.15 with no BoardKeys yet starts from BoardKey. ENVARC:, copied to ENV:. */
void cfg_key_load(char *keys, unsigned cap) {
    if (read_file("ENV:webadf/BoardKeys", keys, cap)) return;
    if (read_file("ENVARC:webadf/BoardKeys", keys, cap)) return;
    if (read_file("ENV:webadf/BoardKey", keys, cap)) return;
    if (read_file("ENVARC:webadf/BoardKey", keys, cap)) return;
    keys[0] = 0;
}
int cfg_key_save(const char *keys, const char *newest) {
    write_one("ENV:", "BoardKeys", keys);
    write_one("ENV:", "BoardKey", newest);
    if (write_one("ENVARC:", "BoardKeys", keys) != 0) return -1;
    return write_one("ENVARC:", "BoardKey", newest);
}
/* The browsing switch (spec 2026-10-30 §2.3): webadf/Browse holds "1" or "0"; anything else, or no file, is off. */
int cfg_browse_load(void) {
    char b[8];
    if (read_file("ENV:webadf/Browse", b, sizeof b)) return b[0] == '1';
    if (read_file("ENVARC:webadf/Browse", b, sizeof b)) return b[0] == '1';
    return 0;
}
int cfg_browse_save(int on) {
    write_one("ENV:", "Browse", on ? "1" : "0");
    return write_one("ENVARC:", "Browse", on ? "1" : "0");
}
/* The writing switch (spec 2026-10-31 §2.4): webadf/Write, "1" or "0"; anything else, or no file, is off. */
int cfg_write_load(void) {
    char b[8];
    if (read_file("ENV:webadf/Write", b, sizeof b)) return b[0] == '1';
    if (read_file("ENVARC:webadf/Write", b, sizeof b)) return b[0] == '1';
    return 0;
}
int cfg_write_save(int on) {
    write_one("ENV:", "Write", on ? "1" : "0");
    return write_one("ENVARC:", "Write", on ? "1" : "0");
}
