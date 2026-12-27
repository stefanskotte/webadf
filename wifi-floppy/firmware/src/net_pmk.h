#ifndef NET_PMK_H
#define NET_PMK_H
// The WPA2 key of a network, made here instead of in the radio chip (bench 2026-12-27). Given a passphrase, the
// CYW43439 derives the key itself -- PBKDF2-HMAC-SHA1, 4096 rounds (IEEE 802.11 J.4) -- once it has found the network,
// and that took it ~2.2 s of every join. This core does it in ~0.3 s, and the chip takes the result as 64 hex digits.
// Nothing is stored: the last NET_PMK_KEEP networks' keys are kept in RAM, so a re-join costs nothing.
// Pure, host-tested against the standard's vectors.
#define NET_PMK_HEX  64
#define NET_PMK_KEEP 4   // CONFIG_NETS_MAX: the saved networks
// The key of (ssid, pass) as 64 lower-case hex digits and a NUL. An ssid over 32 octets or a passphrase outside 8..63
// has no such key: NULL, and the caller hands the passphrase to the chip as it is. Not reentrant (core1 only).
const char *net_pmk_hex(const char *ssid, const char *pass);
#endif
