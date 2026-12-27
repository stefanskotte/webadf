#!/usr/bin/env bash
# Builds romnettest (romnet phase 3's bench program, romnettest.c) with the m68k-amigaos toolchain the repo pins
# (tools/paulanet-driver/test.sh's image), and a bootable ADF that runs it: romnettest in its root, s/startup-sequence
# running `romnettest <frames>` (a session a frame) then `romnettest <stream> stream` (the rate). Boots on any
# Kickstart from 1.3 (OFS); needs no Workbench.
# Usage: wifi-rom/firmware/romnet/build.sh [frames] [stream frames]   (100, 500)  -> build/romnettest, build/romnettest.adf
# Needs Docker and xdftool (amitools).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
fw="$(cd "$here/.." && pwd)"
frames="${1:-100}"
streamed="${2:-500}"
img='amigadev/crosstools@sha256:bf5c0e37d2b60cf2aca93225558a7b6357e4598f8c82d04cdcb6a8268c9035d1'
out="$here/build"
mkdir -p "$out"
# The driver's build id (INFO, `rom xfer stats` on the main board): the first 32 bits of a SHA-256 of its sources, so
# the bench can tell which romnet.device the Amiga runs.
sha() { if command -v sha256sum >/dev/null; then sha256sum; else shasum -a 256; fi | cut -c1-8; }
id="$(cat "$here/device/romnet_device.c" "$here/rn_client.c" "$here/rn_client.h" "$here/rn_copy68k.h" "$here/rn_link.h" "$here/rn_stream.c" "$here/rn_stream.h" "$here/rn_stream_dev.h" "$fw/adapter/src/romnet_proto.h" | sha)"
echo "romnet.device build id $id"
docker run --rm -e id="$id" -v "$fw:/w" -w /w "$img" sh -euc '
  m68k-amigaos-gcc -noixemul -m68000 -O2 -std=gnu11 -Wall -Werror -I adapter/src -I romnet -s \
    -o romnet/build/romnettest romnet/romnettest.c romnet/rn_client.c
  m68k-amigaos-gcc -noixemul -m68000 -Os -std=gnu11 -Wall -Werror -Wcast-align -I adapter/src -I romnet -s \
    -o romnet/build/NetProbe romnet/netprobe.c romnet/rn_client.c
  m68k-amigaos-gcc -noixemul -m68000 -Os -std=gnu11 -Wall -Werror -I adapter/src -I romnet -s \
    -o romnet/build/opentest romnet/opentest.c
  m68k-amigaos-gcc -noixemul -m68000 -O2 -std=gnu11 -Wall -Werror -Wcast-align -fomit-frame-pointer -nostartfiles \
    -fno-tree-loop-distribute-patterns -I adapter/src -I romnet -s -DRN_BUILD_ID=0x$id -o romnet/build/romnet.device romnet/device/romnet_device.c \
    romnet/rn_client.c romnet/rn_stream.c'
# Nothing a session runs may be in ROM (session_check.py: a library call, or libnix's 32-bit multiply/divide helpers, which
# call utility.library; bench 2026-11-30). Each object's listing, checked from the functions its sessions start at.
docker run --rm -v "$fw:/w" -w /w "$img" sh -euc '
  cd romnet/build
  for f in romnettest rn_client device/romnet_device netprobe; do
    m68k-amigaos-gcc -noixemul -m68000 -O2 -std=gnu11 -fomit-frame-pointer -fno-tree-loop-distribute-patterns -I ../../adapter/src -I .. -c -o check.o ../$f.c
    m68k-amigaos-objdump -dr check.o > $(basename $f).dis
  done
  m68k-amigaos-gcc -noixemul -m68000 -O2 -std=gnu11 -I ../../adapter/src -I .. -o check ../romnettest.c ../rn_client.c
  m68k-amigaos-objdump -dr check > romnettest-linked.dis
  m68k-amigaos-gcc -noixemul -m68000 -O2 -std=gnu11 -fomit-frame-pointer -nostartfiles -fno-tree-loop-distribute-patterns -I ../../adapter/src -I .. -o check \
    ../device/romnet_device.c ../rn_client.c ../rn_stream.c
  m68k-amigaos-objdump -dr check > romnet_device-linked.dis
  m68k-amigaos-gcc -noixemul -m68000 -O2 -std=gnu11 -I ../../adapter/src -I .. -o check ../netprobe.c ../rn_client.c
  m68k-amigaos-objdump -dr check > netprobe-linked.dis
  rm check.o check'
python3 "$here/session_check.py" "$out/romnettest.dis" "$out/romnettest-linked.dis" '^_(ses_|pc_)'
python3 "$here/session_check.py" "$out/rn_client.dis" "$out/romnettest-linked.dis" '.'
python3 "$here/session_check.py" "$out/romnet_device.dis" "$out/romnet_device-linked.dis" '^_(ses_|c_)'
python3 "$here/session_check.py" "$out/netprobe.dis" "$out/netprobe-linked.dis" '^_(ses_|pc_)'
# romnet.device has no startup code (-nostartfiles): nothing opens utility.library, and libnix's 32-bit multiply and
# divide go through it. None anywhere in the device, sessions or not (bench 2026-11-30, 945b55d8: a multiply in the VBL
# server crashed the Amiga at AddNetInterface, 8000 0003). And no packed structure in the driver (a misaligned word is an
# address error on a 68000; -Wcast-align above).
if grep -nE "^[0-9a-f]+ <(___(u?(div|mod)|mul)si3|_UtilityBase|___UtilityBase)>:" "$out/romnet_device-linked.dis"; then
  echo "romnet.device links libnix's arithmetic (utility.library, never opened in a device): no 32-bit * or / in it" >&2
  exit 1
fi
if grep -nE "__attribute__\s*\(\(\s*packed|#pragma\s+pack" "$here/device/romnet_device.c" "$here/rn_client.c" "$here/rn_client.h" "$here/rn_link.h" "$here/rn_stream.c" "$here/rn_stream.h"; then
  echo "romnet.device: no packed structures (a misaligned word is an address error on a 68000)" >&2
  exit 1
fi
echo "romnet.device: no libnix arithmetic, no packed structures"
printf 'romnettest %s\nromnettest %s stream\n' "$frames" "$streamed" > "$out/startup-sequence"
rm -f "$out/romnettest.adf"
xdftool "$out/romnettest.adf" create + format romnettest + boot install \
  + write "$out/romnettest" romnettest + protect romnettest rwed \
  + makedir s + write "$out/startup-sequence" s/startup-sequence >/dev/null
xdftool "$out/romnettest.adf" list
# The install disk (phase 4): romnet.device, its interface file, Install, ReadMe, romnettest, and (phase 5) Transfer,
# the committed pinned build (tools/receive), checked here as the PaulaNET disk's build checks it.
repo="$(cd "$fw/../.." && pwd)"
transfer="$repo/tools/receive/dist/Transfer"
sha256() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
[ "$(sha256 "$transfer")" = "$(cat "$repo/tools/receive/receive.sha256")" ] \
  || { echo "FAIL: tools/receive/dist/Transfer is not the binary pinned in tools/receive/receive.sha256" >&2; exit 1; }
rm -f "$out/romnet-install.adf"
xdftool "$out/romnet-install.adf" create + format romnet \
  + write "$out/romnet.device" romnet.device + write "$here/install/romnet0" romnet0 \
  + write "$here/install/Install" Install + protect Install srwed + write "$here/install/ReadMe" ReadMe \
  + write "$out/romnettest" romnettest + protect romnettest rwed \
  + write "$transfer" Transfer + protect Transfer rwed + write "$repo/tools/receive/dist/Transfer.info" Transfer.info >/dev/null
xdftool "$out/romnet-install.adf" list
cmp -s "$out/romnet.device" "$here/dist/romnet.device" || echo "note: build/romnet.device differs from dist/romnet.device, which the network driver disk (tools/paulanet-disk) pins: to ship it, copy it to dist/ and update dist/romnet.sha256"
echo "built $out/romnet-install.adf ($(wc -c < "$out/romnet.device" | tr -d ' ') bytes of romnet.device)"
echo "built $out/romnettest.adf ($(wc -c < "$out/romnettest" | tr -d ' ') bytes of romnettest; it runs: romnettest $frames, then romnettest $streamed stream)"
