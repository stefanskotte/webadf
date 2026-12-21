#!/usr/bin/env bash
# Builds the network driver disk, PaulaNET: (PaulaNET and, since webadf#9, romnet too) (spec docs/superpowers/specs/2026-10-12-paulanet-phase3-network-setting-design.md §2).
# PaulaNET.device is webadf's LZ4 build of Rob's driver (tools/paulanet-driver/).
# Built from Rob Smith's own disk (third-party/paulanet/, pinned): his PaulaNET.device is replaced by the LZ4 build,
# his PaulaNET Config stays, and our Install script, ReadMe, Transfer and their icons are added.
# Deterministic: the same inputs give the same bytes, whose sha256 is pinned in paulanet-disk.sha256.
# Usage: tools/paulanet-disk/build.sh <out.adf>     Needs xdftool (amitools 0.4.0). Transfer comes from tools/receive/dist/.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
out="$1"
# Debian has no shasum without perl; macOS has no sha256sum.
sha256() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
base="$repo/third-party/paulanet/PaulaNET-0afd5fa.adf"
base_sha=d55d605c020e9204bec3fba07ea1519b1e04c2d85d8e56daf547d1cc23c537d0
[ "$(sha256 "$base")" = "$base_sha" ] || { echo "FAIL: $base is not the pinned image"; exit 1; }
# amitools' own interpreter (xdftool's shebang), so xdf_fixed.py imports the same amitools.
py="$(head -1 "$(command -v xdftool)" | sed 's/^#!//')"
xdf() { TZ=UTC "$py" -I "$here/xdf_fixed.py" "$@" </dev/null; }
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cp "$base" "$tmp/disk.adf"
# Transfer, was Receive (spec 2026-10-16 §5): the committed pinned build, checked here so a stale copy fails the disk build.
cp "$repo/tools/receive/dist/Transfer" "$tmp/Transfer"
[ "$(sha256 "$tmp/Transfer")" = "$(cat "$repo/tools/receive/receive.sha256")" ] \
  || { echo "FAIL: tools/receive/dist/Transfer is not the binary pinned in tools/receive/receive.sha256"; exit 1; }
# The driver (spec 2026-10-18 §4): webadf's LZ4 build of Rob's PaulaNET.device, the committed pinned binary.
cp "$repo/tools/paulanet-driver/dist/PaulaNET.device" "$tmp/PaulaNET.device"
[ "$(sha256 "$tmp/PaulaNET.device")" = "$(cat "$repo/tools/paulanet-driver/driver.sha256")" ] \
  || { echo "FAIL: tools/paulanet-driver/dist/PaulaNET.device is not the binary pinned in tools/paulanet-driver/driver.sha256"; exit 1; }
# romnet.device (webadf#9: one driver disk for both boards): the committed pinned build of wifi-rom's driver.
rn="$repo/wifi-rom/firmware/romnet"
cp "$rn/dist/romnet.device" "$tmp/romnet.device"
[ "$(sha256 "$tmp/romnet.device")" = "$(cat "$rn/dist/romnet.sha256")" ] \
  || { echo "FAIL: wifi-rom/firmware/romnet/dist/romnet.device is not the binary pinned in dist/romnet.sha256"; exit 1; }
# NetProbe (Install's detection: a wifirom answering, DF1 holding this disk), the committed pinned build.
cp "$rn/dist/NetProbe" "$tmp/NetProbe"
[ "$(sha256 "$tmp/NetProbe")" = "$(cat "$rn/dist/NetProbe.sha256")" ] \
  || { echo "FAIL: wifi-rom/firmware/romnet/dist/NetProbe is not the binary pinned in dist/NetProbe.sha256"; exit 1; }
xdftool "$tmp/disk.adf" read "PaulaNET Config.info" "$tmp/tool.info"
python3 -I "$here/make_icon.py" "$tmp/tool.info" "C:IconX" "$tmp/Install.info"
python3 -I "$here/make_icon.py" "$tmp/tool.info" "SYS:Utilities/MultiView" "$tmp/ReadMe.info"
# Transfer's own icon (Transfer 2.7, plan 2026-11-01 ruling R14): made from its source in tools/receive/icon/, and the
# committed tools/receive/dist/Transfer.info must be that same file.
python3 -I "$repo/tools/receive/icon/make_transfer_icon.py" "$repo/tools/receive/icon/transfer-icon.txt" "$tmp/Transfer.info"
cmp -s "$tmp/Transfer.info" "$repo/tools/receive/dist/Transfer.info" \
  || { echo "FAIL: tools/receive/dist/Transfer.info is not what tools/receive/icon/ makes -- regenerate it"; exit 1; }
cp "$here/Install" "$here/ReadMe" "$here/eth0" "$rn/install/romnet0" "$tmp/"
( cd "$tmp" && xdf disk.adf delete PaulaNET.device + write PaulaNET.device + write Install + write Install.info + write ReadMe + write ReadMe.info \
                + write Transfer + write Transfer.info + protect Install srwed + protect Transfer rwed \
                + write romnet.device + write eth0 + write romnet0 + write NetProbe + protect NetProbe rwed )
# Not bootable (2026-12-21): Rob's image carries DOS\1 with a VALID boot checksum and all-zero boot code. With DF0
# empty, Kickstart boots DF1, runs the zeros and gurus 8000000B (Line-F) -- an A1200 with no disk in DF0, traced on
# the bus. A zero checksum is what a formatted, non-bootable data disk has (xdftool format writes it too); the disk
# still mounts. check.py fails if the checksum is ever valid again.
python3 -I -c 'import sys; f=open(sys.argv[1],"r+b"); f.seek(4); f.write(bytes(4)); f.close()' "$tmp/disk.adf"
xdftool "$tmp/disk.adf" list > "$tmp/list.txt"
python3 -I "$here/check.py" "$tmp/disk.adf" "$tmp/list.txt"
xdftool "$tmp/disk.adf" read PaulaNET.device "$tmp/driver"
cmp -s "$tmp/driver" "$repo/tools/paulanet-driver/dist/PaulaNET.device" \
  && echo "PASS PaulaNET.device is webadf's LZ4 build (tools/paulanet-driver/dist)" \
  || { echo "FAIL: PaulaNET.device differs from tools/paulanet-driver/dist/"; exit 1; }
xdftool "$tmp/disk.adf" read Transfer "$tmp/transfer.back"
cmp -s "$tmp/transfer.back" "$tmp/Transfer" \
  && echo "PASS Transfer is the pinned binary" || { echo "FAIL: Transfer on the disk differs from tools/receive/dist/"; exit 1; }
xdftool "$tmp/disk.adf" read romnet.device "$tmp/rn.back"
cmp -s "$tmp/rn.back" "$rn/dist/romnet.device" \
  && echo "PASS romnet.device is the pinned build (wifi-rom/firmware/romnet/dist)" || { echo "FAIL: romnet.device differs"; exit 1; }
cp "$tmp/disk.adf" "$out"
got="$(sha256 "$out")"
echo "$got  $out"
[ -f "$here/paulanet-disk.sha256" ] || { echo "FAIL: $here/paulanet-disk.sha256 is missing -- the pin is mandatory"; exit 1; }
if [ "$(cat "$here/paulanet-disk.sha256")" != "$got" ]; then
  echo "FAIL: not the pinned disk ($(cat "$here/paulanet-disk.sha256")) -- an input changed; the server's PAULANET_DISK_SHA256 must change with it"
  exit 1
fi
