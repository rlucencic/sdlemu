#!/usr/bin/env python3
"""report.py samples.txt [top]: the sampler's PCs as functions, per thread.

Each PC goes to the mapping it falls in; in an ELF file (the program, a
library) to the symbol at or below it (nm, the program's static functions
too), else to the mapping's name.
"""
import bisect
import collections
import os
import re
import subprocess
import sys

path = sys.argv[1]
top = int(sys.argv[2]) if len(sys.argv) > 2 else 20

maps, samples = [], []
for line in open(path):
    if line.startswith("M "):
        f = line[2:].split()
        lo, hi = (int(x, 16) for x in f[0].split("-"))
        if "x" in f[1]:
            maps.append((lo, hi, int(f[2], 16), f[5] if len(f) > 5 else "[anon]"))
    elif line.startswith("S "):
        _, tid, pc = line.split()
        samples.append((int(tid), int(pc, 16)))
maps.sort()

cache = {}


def symbols(elf):
    """(file offset -> vaddr segments, sorted symbol addresses, names)"""
    if elf in cache:
        return cache[elf]
    segs, addrs, names = [], [], []
    try:
        out = subprocess.run(["readelf", "-lW", elf], capture_output=True, text=True).stdout
        for m in re.finditer(r"LOAD\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+0x[0-9a-f]+\s+0x([0-9a-f]+)", out):
            segs.append(tuple(int(x, 16) for x in m.groups()))
        syms = {}
        for flags in (["-n", "--defined-only"], ["-D", "-n", "--defined-only"]):
            out = subprocess.run(["nm", "-C"] + flags + [elf], capture_output=True, text=True).stdout
            for l in out.splitlines():
                p = l.split(" ", 2)
                if len(p) == 3 and p[1] in "tTwWiI":
                    syms.setdefault(int(p[0], 16), p[2])
        for a in sorted(syms):
            addrs.append(a)
            names.append(syms[a])
    except OSError:
        pass
    cache[elf] = (segs, addrs, names)
    return cache[elf]


def name(pc):
    i = bisect.bisect_right(maps, (pc, float("inf"))) - 1
    if i < 0 or not (maps[i][0] <= pc < maps[i][1]):
        return "[unknown]"
    lo, hi, off, elf = maps[i]
    short = os.path.basename(elf)
    if not elf.startswith("/"):
        return short
    segs, addrs, names = symbols(elf)
    foff = pc - lo + off
    vaddr = foff
    for o, v, sz in segs:
        if o <= foff < o + sz:
            vaddr = foff - o + v
    j = bisect.bisect_right(addrs, vaddr) - 1
    fn = names[j] if j >= 0 else "?"
    return fn if short.startswith("sdl") else f"{short}:{fn}"


by_thread = collections.defaultdict(collections.Counter)
for tid, pc in samples:
    by_thread[tid][name(pc)] += 1
total = len(samples)
print(f"{total} samples (1 kHz of CPU time: {total / 1000:.1f} s of CPU)")
for tid, counts in sorted(by_thread.items(), key=lambda kv: -sum(kv[1].values())):
    n = sum(counts.values())
    if n < total * 0.02:
        continue
    print(f"  thread {tid}: {n} samples ({100 * n / total:.1f}%)")
    for fn, c in counts.most_common(top):
        print(f"    {100 * c / n:5.1f}%  {fn[:90]}")
