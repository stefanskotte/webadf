#include "fw_version.h"

#include <string.h>

static bool digits(const char **p) {
    const char *s = *p;
    while (**p >= '0' && **p <= '9') (*p)++;
    return *p > s;
}

bool fw_adapter_version(const char *fw, char *out, size_t cap) {
    if (cap) out[0] = 0;
    static const char PREFIX[] = "romserve ";
    if (!fw || !cap || strncmp(fw, PREFIX, sizeof PREFIX - 1)) return false;
    const char *s = fw + sizeof PREFIX - 1, *p = s;
    if (!digits(&p) || *p++ != '.' || !digits(&p) || *p++ != '.' || !digits(&p)) return false;
    if (*p == '+' || *p == '-') {
        for (p++; (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '.' ||
                  *p == '+' || *p == '-'; p++) {}
    }
    if (*p && *p != ' ') return false;
    size_t n = (size_t)(p - s);
    if (n >= cap) return false;
    memcpy(out, s, n);
    out[n] = 0;
    return true;
}
