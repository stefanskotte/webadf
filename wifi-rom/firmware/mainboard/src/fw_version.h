#pragma once
/*
 * The version an adapter reports in its HELLO firmware string: "romserve <version> <date>" ("romserve 0.2.0+g1a2b3c4
 * Nov 29 2026"). Before the one-version scheme the string was "romserve Nov 29 2026 12:00:00": no version, which this
 * reports as unknown (false), as it does for anything else that isn't "romserve x.y.z[suffix] ...". Pure (host-tested:
 * test/test_fwver.c).
 */
#include <stdbool.h>
#include <stddef.h>

#define FW_VERSION_MAX 32   // out buffer size that holds any version this accepts (its NUL included)

// Copies the version token (the first word after "romserve ") to out: x.y.z, then optionally + or - and
// [0-9A-Za-z.+-] (a git suffix, "-dirty"). False, out "", when absent, malformed or longer than cap - 1.
bool fw_adapter_version(const char *fw, char *out, size_t cap);
