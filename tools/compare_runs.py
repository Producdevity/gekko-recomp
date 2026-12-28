#!/usr/bin/env python3
"""Compares a game's memory, graphics stream and audio between two host builds, in virtual time.

Usage: python3 -I compare_runs.py --old BUILD_DIR --new BUILD_DIR --work DIR [--seconds N] [--saves DIR]
                                  [--plan FILE] [--config FILE] [--symbols FILE] DISC
Exits with 1 if the new build differs, 2 if a run fails or the old build differs from itself.
"""

import argparse
import glob
import os
import shutil
import struct
import subprocess
import sys

MEM1_SIZE = 0x01800000
PAGE = 4096
# OSThread and the list of all threads.
FIRST_THREAD, NEXT_THREAD, STACK_BASE, STACK_END = 0x800000DC, 0x2FC, 0x304, 0x308


def address(offset):
    return 0x80000000 + offset if offset < MEM1_SIZE else 0x90000000 + offset - MEM1_SIZE


def word(ram, at):
    offset = at - 0x80000000 if at < 0x90000000 else at - 0x90000000 + MEM1_SIZE
    return struct.unpack_from(">I", ram, offset)[0] if 0 <= offset <= len(ram) - 4 else 0


def stacks(ram):
    found, seen, thread = [], set(), word(ram, FIRST_THREAD)
    while thread and thread not in seen:
        seen.add(thread)
        ends = word(ram, thread + STACK_BASE), word(ram, thread + STACK_END)
        found.append((min(ends), max(ends)))
        thread = word(ram, thread + NEXT_THREAD)
    return found


def changed_words(a, b):
    if len(a) != len(b):
        raise ValueError("the runs have different memory sizes")
    return {
        address(at)
        for page in range(0, len(a), PAGE)
        if a[page : page + PAGE] != b[page : page + PAGE]
        for at in range(page, min(page + PAGE, len(a)), 4)
        if a[at : at + 4] != b[at : at + 4]
    }


def first_difference(a, b):
    """None if equal, else the index of the first item that differs."""
    if a == b:
        return None
    return next((n for n, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))


def compare(old, again, new):
    """Each run is (ram, graphics hashes, audio). Returns (lines, whether new differs, whether old repeats)."""
    lines, repeats, differs = [], True, False
    for name, part, unit in (("graphics", 1, "MiB"), ("audio", 2, "bytes")):
        if first_difference(old[part], again[part]) is not None:
            repeats = False
            lines.append(f"{name}: the old build differs from itself")
            continue
        at = first_difference(old[part], new[part])
        differs |= at is not None
        lines.append(f"{name}: same, {len(new[part])} {unit}" if at is None else f"{name}: DIFFERENT after {at} {unit}")
    varying = changed_words(old[0], again[0])
    changed = changed_words(old[0], new[0]) - varying
    ranges = stacks(old[0])
    outside = sorted(at for at in changed if not any(low <= at < high for low, high in ranges))
    differs |= bool(outside)
    lines.append(
        f"memory: {len(outside)} words differ, and {len(changed) - len(outside)} in thread stacks"
        f" ({len(varying)} that vary between runs left out)"
    )
    lines += [f"  {at:08x}: {word(old[0], at):08x} -> {word(new[0], at):08x}" for at in outside[:40]]
    if len(outside) > 40:
        lines.append(f"  and {len(outside) - 40} more")
    return lines, differs, repeats


def fail(why):
    print(why)
    sys.exit(2)


def run(name, build, options):
    work = os.path.join(options.work, name)
    if os.path.exists(work):
        fail(f"{work} exists: use a new work folder")
    saves = os.path.join(work, "saves")
    if options.saves:
        shutil.copytree(options.saves, saves)
    else:
        os.makedirs(saves)
    paths = {
        key: os.path.join(work, file)
        for key, file in (("GCRT_GX_HASH", "graphics"), ("GCRT_WAV", "audio.wav"), ("GCBE_BLOB", "code.gcbe"))
    }
    translate = [os.path.join(build, "gcbe"), "--disc", options.disc, "--virtual-time", "--out", paths["GCBE_BLOB"]]
    if sys.platform == "darwin":
        translate.append("--no-zero-mem")  # macOS reserves the low 4 GiB
    for option in ("config", "symbols"):
        if getattr(options, option):
            translate += [f"--{option}", getattr(options, option)]
    environment = {
        **os.environ,
        **paths,
        "GCRT_VIRTUAL_TIME": "1",
        "GCRT_SAVES": saves,
        "GCRT_RAM_DUMP": f"{work}:{options.seconds - 1}:1:{options.seconds - 1}",
    }
    if options.plan:
        environment["GCRT_NAV"] = options.plan
    with open(os.path.join(work, "log"), "wb") as log:
        for command in (translate, [os.path.join(build, "gc-headless-gcbe"), options.disc, str(options.seconds)]):
            status = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, env=environment, cwd=work).returncode
            if status:
                fail(f"{name}: {os.path.basename(command[0])} returned {status}, see {log.name}")
    memory = b""
    for part in ("ram", "mem2"):
        for file in glob.glob(os.path.join(glob.escape(work), part + "-*.bin")):
            with open(file, "rb") as dump:
                memory += dump.read()
    if not memory:
        fail(f"{name}: the run ended before {options.seconds - 1} s, see {work}/log")
    with open(paths["GCRT_GX_HASH"]) as graphics, open(paths["GCRT_WAV"], "rb") as audio:
        return memory, graphics.read().split(), audio.read()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--seconds", type=float, default=120)
    for option in ("old", "new", "work"):
        parser.add_argument(f"--{option}", type=os.path.abspath, required=True)
    for option in ("saves", "plan", "config", "symbols"):
        parser.add_argument(f"--{option}", type=os.path.abspath)
    parser.add_argument("disc", type=os.path.abspath)
    options = parser.parse_args()
    lines, differs, repeats = compare(
        *(
            run(name, build, options)
            for name, build in (("old", options.old), ("old-again", options.old), ("new", options.new))
        )
    )
    print("\n".join(lines))
    sys.exit(1 if differs else 0 if repeats else 2)


if __name__ == "__main__":
    main()
