#!/usr/bin/env python3
"""Writes the layout file that places a game's hot code together (Layout in recompiler/a64_backend.hpp).

  gcbe --disc GAME ... --blocks blocks.txt --out record.gcbe      (and the port's own options)
  GCRT_VIRTUAL_TIME=1 GCBE_BLOB=record.gcbe GCRT_BLOCKS=run1.txt gc-headless-gcbe GAME SECONDS
  layout.py blocks.txt run1.txt [run2.txt ...] > layout.list
"""
import sys
from bisect import bisect_right
from collections import Counter, defaultdict

LIMIT = 6500  # instructions in one chain of callers and callees, about 64 KB of generated code


def main(blocks_path, *runs):
    def lines(path):
        with open(path) as f:
            game = f.readline().split()
            if len(game) != 2 or game[0] != "dol":
                sys.exit(f"{path} was not written by gcbe --blocks or GCRT_BLOCKS")
            return game[1], f.readlines()

    game, listed = lines(blocks_path)
    functions = [[int(x, 16) for x in line.split()] for line in listed]
    functions.sort()
    starts = [f[0] for f in functions]
    size = {a: (b - a) // 4 for f in functions for a, b in zip(f, f[1:])}

    def owner(block):
        return starts[bisect_right(starts, block) - 1]

    ran, callers = Counter(), defaultdict(Counter)
    entries = set(starts)
    for path in runs:
        recorded, steps = lines(path)
        if recorded != game:
            sys.exit(f"{path} is from another version of the game than {blocks_path}")
        for line in steps:
            source, block, count = line.split()
            source, block, count = int(source, 16), int(block, 16), int(count)
            if block not in size:
                continue
            ran[block] += count
            if block in entries and source in size and owner(source) != block:
                callers[block][owner(source)] += count

    hot = {f[0]: f for f in functions if any(ran[b] for b in f[:-1])}
    words = {s: sum(size[b] for b in f[:-1] if ran[b]) for s, f in hot.items()}
    weight = {s: sum(size[b] * ran[b] for b in f[:-1]) for s, f in hot.items()}

    # Each function joins the chain of its most frequent caller, the busiest functions first.
    chain = {s: [s] for s in hot}
    head = {s: s for s in hot}
    for s in sorted(hot, key=lambda s: -weight[s] / words[s]):
        if not callers[s]:
            continue
        caller = head[callers[s].most_common(1)[0][0]]
        if caller == head[s] or head[s] != s or words[caller] + words[s] > LIMIT:
            continue
        for member in chain[s]:
            head[member] = caller
        chain[caller] += chain.pop(s)
        words[caller] += words[s]
        weight[caller] += weight[s]

    print("dol", game)
    for top in sorted(chain, key=lambda s: -weight[s] / words[s]):
        for s in chain[top]:
            f, unused = hot[s], []
            for a, b in zip(f, f[1:]):
                if ran[a]:
                    continue
                if unused and unused[-1][1] == a:
                    unused[-1][1] = b
                else:
                    unused.append([a, b])
            print("%x" % s, *("%x-%x" % (a, b) for a, b in unused))


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
