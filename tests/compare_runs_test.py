import importlib.util
import struct
import sys

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("compare_runs", sys.argv[1])
compare_runs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(compare_runs)

THREAD, STACK = 0x80002000, 0x80004000


def ram(**words):
    memory = bytearray(0x8000)
    base = {
        compare_runs.FIRST_THREAD: THREAD,
        THREAD + compare_runs.STACK_BASE: STACK + 0x1000,
        THREAD + compare_runs.STACK_END: STACK,
    }
    for at, value in {**base, **{int(at[1:], 16): value for at, value in words.items()}}.items():
        struct.pack_into(">I", memory, at - 0x80000000, value)
    return bytes(memory)


GRAPHICS, AUDIO = ["a", "b", "c"], b"0123"
OLD = ram(), GRAPHICS, AUDIO
cases = [
    ("same", OLD, OLD, (False, True)),
    ("memory", OLD, (ram(x80006000=1), GRAPHICS, AUDIO), (True, True)),
    ("stack only", OLD, (ram(x80004010=1), GRAPHICS, AUDIO), (False, True)),
    ("varies by itself", (ram(x80006000=2), GRAPHICS, AUDIO), (ram(x80006000=1), GRAPHICS, AUDIO), (False, True)),
    ("graphics", OLD, (ram(), ["a", "x", "c"], AUDIO), (True, True)),
    ("shorter graphics", OLD, (ram(), ["a", "b"], AUDIO), (True, True)),
    ("audio", OLD, (ram(), GRAPHICS, b"0124"), (True, True)),
    ("old build not repeatable", (ram(), ["x"], AUDIO), OLD, (False, False)),
]
failures = 0
for name, again, new, expected in cases:
    lines, *result = compare_runs.compare(OLD, again, new)
    if tuple(result) != expected:
        failures += 1
        print(f"FAIL {name}: {result}, expected {expected}\n" + "\n".join(lines))
if compare_runs.address(compare_runs.MEM1_SIZE + 8) != 0x90000008:
    failures += 1
    print("FAIL MEM2 address")
print(f"{len(cases) + 1} checks, {failures} failures")
sys.exit(bool(failures))
