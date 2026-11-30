#!/usr/bin/env bash
# romnet.device's DOWN loop (rn_copy68k.h) on a 68000 under vamos, against the C reference, and again under a memory
# trace: no word or long access at an odd address (a real 68000's address error). Needs Docker and vamos.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; fw="$(cd "$here/../.." && pwd)"; repo="$(cd "$fw/../.." && pwd)"
img='amigadev/crosstools@sha256:bf5c0e37d2b60cf2aca93225558a7b6357e4598f8c82d04cdcb6a8268c9035d1'
out="$here/../build/copytest"; mkdir -p "$out/vols"
docker run --rm -v "$fw:/w" -w /w "$img" sh -euc '
  m68k-amigaos-gcc -noixemul -m68000 -O2 -std=gnu11 -Wall -Werror -I adapter/src -I romnet -s -o romnet/build/copytest/copytest romnet/test/copytest.c'
py="$(head -1 "$(command -v vamos)" | sed 's/^#!//')"
vam() {
  (cd "$out/vols" && "$py" - "$out/vols" "$out/copytest" "$@" <<'PY'
import sys, time
time.clock = time.perf_counter
from amitools.tools.vamos import main
vols, prog = sys.argv[1], sys.argv[2]
tr = ['-t'] if sys.argv[3:4] == ['-t'] else []
sys.argv = ['vamos', '--vols-base-dir', vols, '-C', '68000', '-m', '8192', '-s', '64'] + tr + [prog]
sys.exit(main())
PY
  )
}
vam > "$out/run.txt" 2>&1 || true
grep -q '^RESULT: PASS' "$out/run.txt" && echo "PASS: 68000 $(grep '^copytest:' "$out/run.txt" | tail -1)" || { echo "FAIL: 68000"; tail -10 "$out/run.txt"; exit 1; }
vam -t 2>&1 >"$out/odd.txt" | python3 "$repo/m68k/lz4/test/tracecheck.py" odd > "$out/odd.err" || true
if grep -q '^RESULT: PASS' "$out/odd.txt" && ! grep -q '^BAD' "$out/odd.err" && grep -q ' accesses traced, 0 bad$' "$out/odd.err"; then
  echo "PASS: 68000 odd ($(tail -1 "$out/odd.err"))"
else echo "FAIL: 68000 odd"; head -5 "$out/odd.err"; exit 1; fi
