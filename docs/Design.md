# Design

## Translation

Two translators have the same behaviour:

- `gcbe` turns the game's executable (DOL) into AArch64 code on the device. The ports ship this one.
- `gekko-recomp` turns it into C, which clang compiles at build time. It is the reference:
  `tests/gcbe_fuzz_*` runs random functions through both and compares registers and memory.

The runtime accepts either result as a `gcrt::Program` (`gcrt/program.hpp`).

The input is the DOL or a disc image, a configuration file for the game, and an optional function list
(dtk's `symbols.txt` from a decompilation project). Call targets missing from the list are added.
Without a list, `recompiler/discover.cpp` finds the functions in three steps:

1. It follows calls, tail calls and jump tables from the entry point.
2. It takes the code left over after each function.
3. It takes data words that point into code.

`gcdiscover` prints or exports the result.

`recompiler/image.hpp` describes the configuration directives. An SDK or game function whose length
and hash match an entry in `recompiler/natives.hpp` is replaced by runtime code.

### Registers and branches

- The C translator writes one function `void f_XXXXXXXX(gc_ctx*)` for each game function.
- Guest registers are kept in locals. Calls, tail branches and returns write back only what the
  calling convention lets the other side read (`recompiler/abi.hpp`):

  | At | Written back |
  |--|--|
  | Tail branches, indirect jumps | r0-r13, f0-f13 with their paired halves, CR fields 0, 1, 5, 6 and 7, CTR, XER, LR |
  | Calls | The same, except that CR1 is the only CR field and the carry flag is left out |
  | Returns | r1-r4, r13, f1, f2, the overflow flags |

  Functions that pass each other values in r14-r31 or f14-f31, as some hand-written assembly does, write
  back everything. `recompiler/register_flow.cpp` finds them among direct calls within a DOL or module; `exact` in the
  configuration marks others. `gcbe` also skips registers whose value hasn't changed.
  A callee can therefore save an older r14-r31 or f14-f31 in its stack frame than the console does.
  Only code that reads its stack uninitialised can see that.
- Branches inside a function become `goto`s. `bctr` goes through a `switch` over the data words that
  point into the function, then through the global function table.
- Interrupts are delivered at the end of each loop iteration, after testing one flag. A loop that only
  rereads memory at fixed addresses, or does so between calls of OSYieldThread, counts as a wait, and the
  runtime sleeps until the next event.
- FPRs are doubles with a separate second half for paired singles. Single operations round to single,
  fused ones once when their operands are singles, and fill both halves. Quantized loads and stores follow
  the GQRs.

### Memory access

Guest address A is at host address `gc_mem + A`, inside a 4 GiB reservation. When the system leaves the
low 4 GiB free, `gcbe` uses address A directly; `GCRT_NO_ZERO_MEM=1` turns this off. Translated code
works only with the layout it was made for, so a change of layout translates the game again.

Accesses to 0xC8000000-0xCFFFFFFF (hardware registers, write-gather pipe, EFB) go to the runtime:

- The generated C checks every access that could reach that range.
- `gcbe` checks addresses the function builds with `lis`, and pointers it stores through twice in a row
  at the same offset. Any other access to the range faults once and is then patched into a call to the
  runtime. `GCBE_IO_LOG=1` lists them.

A GameCube's 0x7E000000-0x7FFFFFFF, where the SDK's VM library pages memory to ARAM, is plain memory: it
never faults, so the library's pager never runs. A game that reads what it put in the paged ARAM itself is
not supported.

An access to unmapped memory ends the program and prints the guest address and call stack.

### REL modules

Wind Waker and Twilight Princess load parts of their code as REL modules. The game's own OSLink picks
the load address and patches the code, so modules are translated after linking. OSLink and OSUnlink
call two empty SDK debugger hooks, OSNotifyLink and OSNotifyUnlink. From there the runtime finds new or
changed modules, translates them into a cache next to the game's code, and adds their functions to the
dispatch table (`backend/modules.cpp`).

A game that always links its modules at the same addresses can list them in `GameInfo::modules`. The first
launch then links and translates them with the executable (`backend/module_linker.cpp`), so the game doesn't
pause for it later. A wrong address only means that the module is translated when the game links it.

A module is translated again when a later link changes its branches. Old code stays mapped, because a
guest stack may still return into it.

## Runtime

### Threads

The game's own Dolphin OS scheduler is translated like the rest of the game. Only `OSSaveContext` and
`OSLoadContext` are replaced. Each guest thread runs on its own host fiber. `OSLoadContext` switches to
the fiber that saved the context, or starts one for a new thread (`runtime/src/os.cpp`).

### Interrupts and exceptions

They are delivered while MSR[EE] is set. The runtime saves the state into the current `OSContext`, as
the console's exception vector does, and runs the handler from the OS exception table. External
interrupts follow the processor interface's cause and mask registers. The decrementer drives `OSAlarm`.

### Time

The host's monotonic clock drives the time base (40.5 MHz on a GameCube, 60.75 MHz on a Wii), the
decrementer, the video beam and an event queue. A timer thread raises the interrupt flag when an event is due.

### Devices

| Device | Covered |
|--|--|
| VI | Display interrupts by beam line |
| SI | Four controller ports, transfers and polling |
| DI | Disc images, through Starlet |
| EXI | Clock, SRAM, UART and memory cards |
| DSP | Boot handshake, ARAM DMA, audio DMA |
| AI | Streaming sample counter |
| PI, MI, CP, PE | Interrupts, FIFO and write-gather pipe |

### Memory cards

Slot A holds the save files of a Dolphin GCI folder in the saves directory. The game sees them as a
16 Mbit flash card that is already unlocked. The card's serial is derived from the SRAM's flash IDs;
the SDK doesn't mount the card otherwise. Changes are written shortly after the last one and on exit. An older
`memcard-a.raw` is imported once and renamed.

### DSP microcode

The uploaded image is recognised by its hash and run by Starlet. See Starlet's
[DSP microcode](https://github.com/Producdevity/starlet/blob/master/docs/DSP-microcode.md) page.

### Graphics

Writes to the gather pipe land in the CPU FIFO in guest memory. They also go to Starlet's decoder while
the command processor is linked to that FIFO. Draw-done and token writes raise pixel-engine interrupts.
With a FIFO breakpoint set, the commands behind it stay in memory until the game moves or clears it.

Copy commands become Starlet display or texture copies, and each video retrace shows the frame buffer.
Texture copies stay on the GPU. `stamp_resident_copies` marks their memory, so that the game's bytes are
used once it writes there again.

The game's thread decodes and records. Starlet's submission thread makes the OpenGL calls.
