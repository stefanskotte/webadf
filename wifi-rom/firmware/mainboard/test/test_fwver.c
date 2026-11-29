// Host tests for fw_adapter_version: the version in an adapter's HELLO firmware string.
// Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <string.h>
#include "fw_version.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void ok(const char *fw, const char *want) {
    char v[FW_VERSION_MAX];
    if (!fw_adapter_version(fw, v, sizeof v) || strcmp(v, want)) {
        printf("  FAIL \"%s\": got \"%s\", want \"%s\"\n", fw, v, want);
        failures++;
    }
}
static void none(const char *fw) {
    char v[FW_VERSION_MAX] = "junk";
    if (fw_adapter_version(fw, v, sizeof v) || v[0]) {
        printf("  FAIL \"%s\": parsed as \"%s\"\n", fw ? fw : "(null)", v);
        failures++;
    }
}

int main(void) {
    ok("romserve 0.2.0 Nov 29 2026", "0.2.0");
    ok("romserve 0.2.0+g1a2b3c4 Nov 29 2026", "0.2.0+g1a2b3c4");
    ok("romserve 0.2.0+g1a2b3c4-dirty Nov 29 2026", "0.2.0+g1a2b3c4-dirty");
    ok("romserve 10.20.30", "10.20.30");               // no date: the token ends at the NUL
    ok("romserve 0.2.0+nogit Nov  1 2026", "0.2.0+nogit");
    ok("romserve 0.0.0+host Jan 1 2026", "0.0.0+host");   // the sim/WinUAE fallback
    none("romserve Nov 29 2026 12:00:00");             // an adapter before the version: no version
    none("romserve ");
    none("romserve");
    none("");
    none(NULL);
    none("other 0.2.0 Nov 29 2026");
    none("romserve 0.2 Nov 29 2026");
    none("romserve 0.2.x Nov 29 2026");
    none("romserve .2.0 Nov 29 2026");
    none("romserve 0.2.0! Nov 29 2026");
    none("romserve 0.2.0\"x Nov 29 2026");              // nothing that would need escaping in the status JSON
    none("romserve 0.2.0+ab_c Nov 29 2026");
    // a version that doesn't fit the buffer: refused whole, never cut
    char small[5];
    CHECK(!fw_adapter_version("romserve 0.2.0 x", small, sizeof small));
    CHECK(small[0] == 0);
    char exact[7];
    CHECK(fw_adapter_version("romserve 0.2.0 x", exact, sizeof exact) && !strcmp(exact, "0.2.0"));
    CHECK(!fw_adapter_version("romserve 0.2.0 x", exact, 0));
    puts(failures ? "FAILED" : "ok");
    return failures != 0;
}
