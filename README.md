# gekko-recomp

gekko-recomp runs GameCube and Wii games natively on 64-bit Linux ARM handhelds. It translates the
game's PowerPC code to ARM code and provides the console hardware the code expects. Graphics,
discs and audio microcode go through [Starlet](https://github.com/Producdevity/starlet).

A port contains no code from the game. On first launch it translates the executable from the
player's own disc and saves the result, so later launches start right away.

[Luigi's Mansion](https://github.com/Producdevity/lm-linux-arm-port) uses it. To see how the
translation and the runtime work, read [docs/Design.md](docs/Design.md).

## Layout

| Folder | Contents |
|--|--|
| `recompiler/` | `gcbe` translates to AArch64, `gekko-recomp` translates to C |
| `backend/` | Loads translated code and translates REL modules |
| `runtime/` | Console memory, CPU state, threads and devices |
| `frontend/` | SDL2 and OpenGL ES 3.1 frontend shared by the ports |
| `tests/`, `tools/` | Tests, a headless runner, disc helpers |

## Building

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

## Using it in a port

Add this directory with `add_subdirectory`, set `GC_FRONTEND=ON` and `STARLET_GLES=ON`, and call:

```cmake
gekko_recompile(target DISC game.iso SYMBOLS symbols.txt CONFIG game.cfg)
```

`SYMBOLS` is optional. Cross builds pass a `gekko-recomp` built for the host as `RECOMPILER`. The
configuration directives (`hle`, `wrap`, `save_context`, `function`, `exact`, `skip`) are described
in `recompiler/image.hpp`.

## Trying a new game

`tools/triage.py` runs discs without any setup and reports how far each one gets: functions
translated, frames reached, the DSP microcode and where it stopped. It uses the host build:

```sh
python3 -I tools/triage.py --bin build/host --work /tmp/triage --seconds 120 game1.iso game2.rvz
```

The work folder gets each disc's image, log and saves, and the results in `triage.md`.

## Profile-guided builds

1. Build an instrumented frontend with
   `-DGC_PROFILE_GENERATE=ON -DGC_PROFILE_RUNTIME=.../libclang_rt.profile-aarch64.a`.
2. Run it on a device with `LLVM_PROFILE_FILE=/tmp/NAME.profraw`. The profile is written on exit.
3. Merge with `llvm-profdata merge -o FILE.profdata *.profraw`.
4. Build with `-DGC_PROFILE_USE=FILE.profdata`.

Game code translated on the device is not part of the profile.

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

## License

gekko-recomp is licensed under the GNU General Public License v3.0; see [LICENSE](LICENSE).
It links Starlet (GPL-3.0) and, through Starlet, the Zstandard decoder (BSD). Code that
gekko-recomp translates from a game disc remains the game's and is not covered by this license.
