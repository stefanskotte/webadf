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
docker run --rm -v "$fw:/w" -w /w "$img" sh -euc '
  m68k-amigaos-gcc -noixemul -m68000 -O2 -std=gnu11 -Wall -Werror -I adapter/src -I romnet -s \
    -o romnet/build/romnettest romnet/romnettest.c romnet/rn_client.c
  m68k-amigaos-gcc -noixemul -m68000 -O2 -std=gnu11 -Wall -Werror -fomit-frame-pointer -nostartfiles -I adapter/src \
    -I romnet -s -o romnet/build/romnet.device romnet/device/romnet_device.c romnet/rn_client.c'
printf 'romnettest %s\nromnettest %s stream\n' "$frames" "$streamed" > "$out/startup-sequence"
rm -f "$out/romnettest.adf"
xdftool "$out/romnettest.adf" create + format romnettest + boot install \
  + write "$out/romnettest" romnettest + protect romnettest rwed \
  + makedir s + write "$out/startup-sequence" s/startup-sequence >/dev/null
xdftool "$out/romnettest.adf" list
# The install disk (phase 4): romnet.device, its interface file, Install, ReadMe, romnettest.
rm -f "$out/romnet-install.adf"
xdftool "$out/romnet-install.adf" create + format romnet \
  + write "$out/romnet.device" romnet.device + write "$here/install/romnet0" romnet0 \
  + write "$here/install/Install" Install + protect Install srwed + write "$here/install/ReadMe" ReadMe \
  + write "$out/romnettest" romnettest + protect romnettest rwed >/dev/null
xdftool "$out/romnet-install.adf" list
echo "built $out/romnet-install.adf ($(wc -c < "$out/romnet.device" | tr -d ' ') bytes of romnet.device)"
echo "built $out/romnettest.adf ($(wc -c < "$out/romnettest" | tr -d ' ') bytes of romnettest; it runs: romnettest $frames, then romnettest $streamed stream)"
