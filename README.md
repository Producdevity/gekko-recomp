# gekko-recomp

gekko-recomp runs GameCube and Wii games natively on 64-bit Linux ARM handhelds. It translates the
game's PowerPC code to ARM code and provides the console hardware that code expects.
[Starlet](https://github.com/Producdevity/starlet) handles graphics, discs and audio microcode.

A port contains no code from the game. The first launch translates the executable from the player's
own disc and saves the result for later launches.

[Luigi's Mansion](https://github.com/Producdevity/lm-linux-arm-port) is built on it.
[docs/Design.md](docs/Design.md) describes the translation and the runtime.

## Layout

| Folder | Contents |
|--|--|
| `recompiler/` | `gcbe` translates to AArch64, `gekko-recomp` translates to C |
| `backend/` | Loads translated code and translates REL modules |
| `runtime/` | Console memory, CPU state, threads and devices |
| `frontend/` | SDL2 and OpenGL ES 3.1 frontend shared by the ports |
| `tests/`, `tools/` | Tests, a headless runner, disc helpers |

## Build

This builds the recompiler, runtime, tests and headless runner on 64-bit ARM macOS or Linux:

```sh
git clone --recurse-submodules https://github.com/Producdevity/gekko-recomp
cd gekko-recomp
cmake -S . -B build/host -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/host && ctest --test-dir build/host
```

| Option | Effect |
|--|--|
| `GC_STARLET_DIR=DIR` | Uses another Starlet checkout |
| `GC_NATIVES_DOL=main.dol` | Tests the built-in replacements of game functions against Luigi's Mansion (GLME01) |
| `GC_NATIVES_SMS_DOL`, `GC_NATIVES_WII_DOL` | The same for Super Mario Sunshine (GMSE01) and New Super Mario Bros. Wii (SMNE01 rev 2) |
| `GC_GAME_DOL=main.dol`, `GC_GAME_CONFIG=game.cfg`, `GC_GAME_SYMBOLS=symbols.txt` | Builds `gc-headless DISC [SECONDS]`, which runs a game without video or sound. Symbols are optional |

`GCRT_SAMPLE=1` makes the headless runner sample the game's thread and name the functions it is in.

## Use in a port

Add this directory with `add_subdirectory`, set `GC_FRONTEND=ON` and `STARLET_GLES=ON`, and call:

```cmake
gekko_recompile(target DISC game.iso SYMBOLS symbols.txt CONFIG game.cfg)
```

`SYMBOLS` is optional. Cross builds pass a `gekko-recomp` built for the host as `RECOMPILER`.
`recompiler/image.hpp` describes the configuration directives (`hle`, `wrap`, `save_context`,
`function`, `exact`, `skip`).

## Try a new game

`tools/triage.py` runs discs without a configuration and reports the functions translated, the
frames reached, the DSP microcode and where each game stopped. It uses the host build:

```sh
python3 -I tools/triage.py --bin build/host --work /tmp/triage --seconds 120 game1.iso game2.rvz
```

The work folder gets each disc's translated code, log and saves, and the results in `triage.md`.
Wii discs must be RVZ or WIA images.

## Compare two builds

A change to translated code can pass every test and still change a game. `tools/compare_runs.py` runs
a game in virtual time with an old and a new host build, and compares main memory, the graphics
stream and the audio:

```sh
python3 -I tools/compare_runs.py --old build/old --new build/host --work /tmp/compare \
    --seconds 200 --saves card-folder --plan route.plan game.iso
```

- `--seconds` must end before the plan does. Memory is compared one second before that.
- The old build runs twice. Memory that differs between those two runs is left out.
- Every run starts with its own copy of `--saves`, or with none. A leftover save changes the run.
- Differences in the graphics stream or the audio mean that the game behaves differently.
- Memory outside the thread stacks can also differ harmlessly: an interrupt saves every register,
  including those that hold nothing of use. Find out what each listed address is.
- A run covers only the code that it reaches, so use several routes.

## Profile-guided optimization

1. Build an instrumented frontend with
   `-DGC_PROFILE_GENERATE=ON -DGC_PROFILE_RUNTIME=.../libclang_rt.profile-aarch64.a`.
2. Run it on a device with `LLVM_PROFILE_FILE=/tmp/NAME.profraw`. The profile is written on exit.
3. Merge with `llvm-profdata merge -o FILE.profdata *.profraw`.
4. Build with `-DGC_PROFILE_USE=FILE.profdata`.

Game code translated on the device is not part of the profile; a layout file does that part.

## Placing a game's hot code together

A port can ship a `layout.list` beside its executable. The device then translates the functions it lists
next to each other, with the parts that never ran moved away, so that the CPU waits less for
instructions. The file holds a hash of the game's executable and addresses, no game code or data. Make it
with the host build:

```sh
gcbe --disc GAME --symbols symbols.txt --config game.cfg --virtual-time --blocks blocks.txt --out record.gcbe
GCRT_VIRTUAL_TIME=1 GCBE_BLOB=record.gcbe GCRT_BLOCKS=level1.txt gc-headless-gcbe GAME 120
python3 -I tools/layout.py blocks.txt level1.txt level2.txt > layout.list
```

- Leave out `--symbols` and `--config` if the port has none, and add `--no-zero-mem` on macOS.
- Take `hle` and `wrap` lines whose functions are in the port's own sources out of the configuration.
- Record the parts of the game that are slow, one run each. `GCRT_INPUT` or `GCRT_NAV` plays them, and
  `GCRT_BLOCKS_FROM=SECONDS` skips the way there.

A new or changed file makes the device translate the game again at the next start. A file that does not fit
the game is left out, and the log says why. `gcbe --layout layout.list` reports the same as an error.

## Sources

- Instruction behaviour: the PowerPC architecture and the 750CL manual (paired singles and
  quantization).
- Hardware registers: YAGCD, the Dolphin SDK headers, and the SDK sources of the decompilation
  projects doldecomp/sms and Moddimation/Yasiki, which also document the DSP task and JAudio mail
  protocols.
- The RVZ writer in the tests: Dolphin's `docs/WiaAndRvz.md`.
- Parts of the AArch64 translator and the zero-based guest memory layout are by
  [kirklandsig](https://github.com/kirklandsig/h700-ports), from the GPL-3.0 engine of h700-ports.

No other code from Dolphin, DolRecomp, XenonRecomp, N64Recomp, WiiCompiled, Aurora or other ports
is used.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

Several fixes for what games expect from the console were found through
[ReCube](https://github.com/Robert-Crabtree/ReCube) by Robert-Crabtree (GPL-3.0). The rule for FIFO breakpoints on
commands that were already read comes from its source.

## License

GPL-3.0, see [LICENSE](LICENSE). gekko-recomp links Starlet (GPL-3.0) and, through Starlet, the
Zstandard decoder (BSD). Code translated from a game disc stays the game's and isn't covered by this
license.
