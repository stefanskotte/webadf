#!/bin/sh
# The main board and the adapter must carry the identical version string for one tree: configures a scratch project
# that calls wifirom_version_header() as both CMakeLists do, builds both headers, compares them.
# Run: sh wifi-rom/firmware/cmake/test_version_header.sh
set -e
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/CMakeLists.txt" <<EOT
cmake_minimum_required(VERSION 3.13)
project(vt NONE)
include($here/wifirom_version.cmake)
wifirom_version_header(main_version WIFIROM_FW_VERSION \${CMAKE_BINARY_DIR}/main.h)
wifirom_version_header(adapter_version ROMSERVE_VERSION \${CMAKE_BINARY_DIR}/adapter.h)
EOT
cmake -S "$tmp" -B "$tmp/b" >/dev/null
cmake --build "$tmp/b" >/dev/null
m=$(sed -n 's/^#define WIFIROM_FW_VERSION "\(.*\)"$/\1/p' "$tmp/b/main.h")
a=$(sed -n 's/^#define ROMSERVE_VERSION "\(.*\)"$/\1/p' "$tmp/b/adapter.h")
want=$(head -1 "$here/../VERSION")
case "$m" in "$want"+*) ;; *) echo "FAIL: main board version '$m' does not start with $want+"; exit 1;; esac
[ -n "$m" ] && [ "$m" = "$a" ] || { echo "FAIL: main board '$m' != adapter '$a'"; exit 1; }
echo "ok: both $m"
