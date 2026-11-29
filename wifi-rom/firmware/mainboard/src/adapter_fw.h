#pragma once
/*
 * The adapter's firmware, carried inside the main board's (generated at build time from the adapter build's
 * romserve.bin by cmake/gen_adapter_fw.cmake: the TBYB update image, the one the main board writes into an adapter's
 * idle slot over the link, FW_BEGIN/DATA/END/BOOT). One version for both: the build refuses an adapter image whose
 * version is not this board's (WIFIROM_FW_VERSION), so a signed main board release carries its adapters' update.
 * In flash (XIP): read it in place.
 */
#include <stdint.h>

extern const uint8_t adapter_fw[];           // the image, adapter_fw_len bytes (romserve.bin as built)
extern const uint32_t adapter_fw_len;
extern const uint8_t adapter_fw_sha256[32];  // SHA-256 over those bytes (what FW_BEGIN carries and FW_END checks)
extern const char adapter_fw_version[];      // its ROMSERVE_VERSION: what its HELLO will name ("romserve <version> ...")
