"""tools/layout.py makes files gcbe accepts, and gcbe refuses files that do not fit the game.

Usage: layout_test.py GCBE FUZZ_DIR
"""

import subprocess
import sys
import tempfile
from pathlib import Path

gcbe, fuzz = sys.argv[1], Path(sys.argv[2])
tool = Path(__file__).resolve().parent.parent / "tools" / "layout.py"
work = Path(tempfile.mkdtemp())
out = work / "out.gcbe"


def translate(*options):
    out.unlink(missing_ok=True)
    return subprocess.run(
        [gcbe, "--dol", fuzz / "fuzz.dol", "--symbols", fuzz / "symbols.txt", "--out", out, *options],
        capture_output=True,
        text=True,
    )


def refused(text, reason):
    path = work / "bad.list"
    path.write_text(text)
    run = translate("--layout", path)
    assert run.returncode == 1 and reason in run.stderr and not out.exists(), (reason, run.returncode, run.stderr)


def layout(*files):
    return subprocess.run([sys.executable, "-I", tool, *files], capture_output=True, text=True)


assert translate().returncode == 0
plain = out.read_bytes()
blocks = work / "blocks.txt"
assert translate("--blocks", blocks).returncode == 0
game, *functions = [line.split() for line in blocks.read_text().splitlines()]
hot, callee = [f for f in functions if len(f) > 4][:2]

counts = work / "counts.txt"
counts.write_text(f"{' '.join(game)}\n0 {hot[0]} 9\n{hot[0]} {callee[0]} 5\n{callee[0]} {hot[2]} 5\n")
made = layout(blocks, counts)
assert made.returncode == 0, made.stderr
header, first, second = made.stdout.splitlines()
assert header.split() == game and {first.split()[0], second.split()[0]} == {hot[0], callee[0]}
line = first if first.split()[0] == hot[0] else second
assert f"{hot[1]}-{hot[2]}" in line.split(), line
good = work / "good.list"
good.write_text(made.stdout)
run = translate("--layout", good)
assert run.returncode == 0 and out.read_bytes() != plain, run.stderr

counts.write_text("dol 1\n")
assert "another version" in layout(blocks, counts).stderr

start, end = int(hot[0], 16), int(hot[-1], 16)
refused("", "not a layout file")
refused(f"{hot[0]}\n", "not a layout file")
refused(f"dol 1\n{hot[0]}\n", "another version of the game")
for bad in (
    f"{start + 4:x}",
    "zz",
    f"{hot[0]}\n{hot[0]}",
    f"{hot[0]} {start:x}-{end + 4:x}",
    f"{hot[0]} {start - 4:x}-{end:x}",
    f"{hot[0]} {end:x}-{start:x}",
    f"{hot[0]} {start + 2:x}-{end:x}",
    f"{hot[0]} 12",
    "",
):
    refused(f"{' '.join(game)}\n{bad}\n", "does not match the game's functions")
