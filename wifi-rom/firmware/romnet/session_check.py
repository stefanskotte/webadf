#!/usr/bin/env python3
"""Checks that no code a romnet session runs is in ROM. Any read outside the session's own words ends the session (the
adapter's stray rule), and the ROM is where the Amiga's libraries are: a library call (jsr -n(aN)) is one, and so is a
32-bit multiply or divide, since the 68000 has no instruction for it and libnix's helpers (__mulsi3, __udivsi3,
__umodsi3, __divsi3, __modsi3) jump into utility.library. Bench 2026-11-30: romnettest's ping waited for its reply with
rn_hsync_ms(), a division, and every session closed ~1 ms after its UP.

Usage: session_check.py OBJECT LINKED ROOTS
  OBJECT: m68k-amigaos-objdump -dr of the object file (its static functions keep their names there);
  LINKED: the same of the linked program (libnix's code resolved: what a helper really does);
  ROOTS: a regex of the function names a session starts at, e.g. '^_(ses_|pc_)' (the session bodies and the rn_client
  callbacks).
Every function the object reaches from a root may use its own code and data and rn_client's functions (_rnc_*, checked
as an object of their own). Any other symbol (memmove, __udivsi3, _SysBase...) is followed in the linked program: neither
it nor anything it calls may make a library call. Exits 1 and names each offence otherwise."""
import bisect
import re
import sys

FUNC = re.compile(r'^([0-9a-f]+) <(\S+)>:$')
INSN = re.compile(r'^\s*([0-9a-f]+):\t')
RELOC = re.compile(r'^\s*[0-9a-f]+: RELOC32\s+(\S+)')
NAMED = re.compile(r'<(_[^>+]+)>')                 # a call or address of a whole function (no +offset)
LIBCALL = re.compile(r'\bj(sr|mp)\s+a[0-7]@\(-\d+\)')   # a library vector: jsr -n(aN)
OWN = re.compile(r'^(\.text|\.data|\.bss|\.rodata|_rnc_\w+)$')


CALL = re.compile(r'\b(jsr|jmp|bsr[sw]?|jbsr)\s+([0-9a-f]+) <')


def linked_rom(path):
    """The linked program: for each named function, whether it (or what it calls) makes a library call."""
    starts, names, body = [], [], {}
    cur = None
    for line in open(path):
        m = FUNC.match(line.rstrip('\n'))
        if m:
            cur = m.group(2)
            starts.append(int(m.group(1), 16))
            names.append(cur)
            body[cur] = []
        elif cur is not None and INSN.match(line):
            body[cur].append(line.strip())

    def region(addr):
        i = bisect.bisect_right(starts, addr) - 1
        return names[i] if i >= 0 else None

    def reaches(name):
        seen, todo = set(), [name]
        while todo:
            n = todo.pop()
            if n in seen or n not in body:
                continue
            seen.add(n)
            for insn in body[n]:
                if LIBCALL.search(insn):
                    return f'{n}: {insn}'
                c = CALL.search(insn)
                if c:
                    todo.append(region(int(c.group(2), 16)))
        return None
    return body, reaches


def main(path, linked, roots):
    lbody, lreaches = linked_rom(linked)
    funcs = {}      # name -> {'addr', 'refs', 'bad'}
    start = {}      # address -> name
    cur = None
    prev = ''
    for line in open(path):
        line = line.rstrip('\n')
        m = FUNC.match(line)
        if m:
            cur = m.group(2)
            funcs[cur] = {'refs': set(), 'bad': [], 'text': []}
            start[int(m.group(1), 16)] = cur
            continue
        if cur is None:
            continue
        f = funcs[cur]
        r = RELOC.match(line)
        if r:
            sym = r.group(1)
            if not OWN.match(sym):
                if sym not in lbody:
                    f['bad'].append(f'{sym}, not code in the program ({prev.strip()})')
                else:
                    why = lreaches(sym)
                    if why:
                        f['bad'].append(f'{sym}, a library call in the end ({why})')
            elif sym == '.text':   # a local function's address: the operand holds it
                f['text'].append(prev)
            continue
        if INSN.match(line):
            prev = line
            for n in NAMED.findall(line):
                f['refs'].add(n)
            if LIBCALL.search(line):
                f['bad'].append(f'a library call ({line.strip()})')
    for f in funcs.values():   # .text relocations: an immediate (#n, decimal) or address (hex) naming a function
        for insn in f['text']:
            ops = insn.split('\t')[-1]
            for v in [int(x) for x in re.findall(r'#(\d+)', ops)] + [int(x, 16) for x in re.findall(r'\b([0-9a-f]+) <', ops)]:
                if v in start:
                    f['refs'].add(start[v])
    want = [n for n in funcs if re.search(roots, n)]
    if not want:
        print(f'{path}: no function matches {roots}: nothing checked', file=sys.stderr)
        return 1
    seen, todo = set(), list(want)
    while todo:
        n = todo.pop()
        if n in seen or n not in funcs:
            continue
        seen.add(n)
        todo.extend(funcs[n]['refs'])
    bad = 0
    for n in sorted(seen):
        for b in funcs[n]['bad']:
            print(f'{path}: {n} runs in a session and reaches ROM code: {b}', file=sys.stderr)
            bad = 1
    if not bad:
        print(f'{path}: {len(seen)} functions a session runs, none in ROM ({", ".join(sorted(want))})')
    return bad


if __name__ == '__main__':
    sys.exit(main(sys.argv[1], sys.argv[2], sys.argv[3]))
