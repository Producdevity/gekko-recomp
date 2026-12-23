# Design

## Translation

There are two translators with the same behaviour. `gcbe` turns the game's executable (DOL) into
AArch64 code on the device; this is what ports ship. `gekko-recomp` turns it into C that clang
compiles at build time, and serves as the reference: `tests/gcbe_fuzz_*` runs random functions
through both and compares registers and memory. The runtime accepts either as a `gcrt::Program`
(`gcrt/program.hpp`).

The input is the DOL or the disc image holding it, a configuration file for the game, and an optional
function list (dtk's `symbols.txt` from a decompilation project). Call targets missing from the list
are added. Without a list, `recompiler/discover.cpp` finds the functions in three steps: it follows
calls, tail calls and jump tables from the entry point, then takes code left over after each
function, then data words that point into code. `gcdiscover` prints or exports the result.

`recompiler/image.hpp` describes the configuration directives. An SDK or game function whose length
and hash match an entry in `recompiler/natives.hpp` is replaced by runtime code.

### Registers and branches

- The C translator writes one function `void f_XXXXXXXX(gc_ctx*)` for each game function.
- Guest registers are kept in locals. Calls, tail branches and returns write back only what the
  calling convention lets the other side read (`recompiler/abi.hpp`):
  - Tail branches and indirect jumps: r0-r13, f0-f13 with their paired halves, CR fields 0, 1, 5, 6
    and 7, CTR, XER and LR.
  - Calls: the same, except that CR1 is the only CR field and the carry flag is left out.
  - Returns: r1-r4, r13, f1, f2 and the overflow flags.

  `exact` in the configuration writes back everything for one function. `gcbe` also skips registers
  whose value hasn't changed.
- Branches inside a function become `goto`s. `bctr` goes through a `switch` over the data words that
  point into the function, then through the global function table.
- Interrupts are delivered at the end of each loop iteration, after testing one flag. A loop that only
  rereads memory at fixed addresses is treated as a wait, and the runtime sleeps until the next event.
- FPRs are doubles with a separate second half for paired singles. Single operations round to single
  and fill both halves. Quantized loads and stores follow the GQRs.

### Memory access

Guest address A is at host address `gc_mem + A`, inside a 4 GiB reservation. `gcbe` uses address A
directly when the system leaves the low 4 GiB free; `GCRT_NO_ZERO_MEM=1` turns this off. Translated
code only works with the layout it was made for, so a change of layout translates the game again.

Accesses to 0xC8000000-0xCFFFFFFF (hardware registers, write-gather pipe, EFB) go to the runtime. The
generated C checks every access that could reach that range. `gcbe` checks only addresses the function
builds with `lis`, and pointers it stores through twice in a row at the same offset. Any other access
to the range faults once and is then patched into a call to the runtime. `GCBE_IO_LOG=1` lists them.
An access to unmapped memory ends the program and prints the guest address and call stack.

### REL modules

Wind Waker and Twilight Princess load parts of their code as REL modules. The game's own OSLink picks
the load address and patches the code, so modules can only be translated after linking. OSLink and
OSUnlink call two empty SDK debugger hooks, OSNotifyLink and OSNotifyUnlink. The runtime uses these to
find new or changed modules, translate them into a cache next to the game's code, and add their
functions to the dispatch table (`backend/modules.cpp`). A module is translated again when a later link
changes its branches. Old code stays mapped because a guest stack may still return into it.

## Runtime

**Threads.** The game's own Dolphin OS scheduler is translated like the rest of the game. Only
`OSSaveContext` and `OSLoadContext` are replaced. Each guest thread runs on its own host fiber, and
`OSLoadContext` switches to the fiber that saved the context, or starts one for a new thread. See
`runtime/src/os.cpp`.

**Interrupts and exceptions** are delivered while MSR[EE] is set. The runtime saves the state into the
current `OSContext`, as the console's exception vector does, and runs the handler from the OS exception
table. External interrupts follow the processor interface's cause and mask registers. The decrementer
drives `OSAlarm`.

**Time.** The host's monotonic clock drives the 40.5 MHz time base, the decrementer, the video beam and
an event queue. A timer thread raises the interrupt flag when an event is due.

**Devices.**

| Device | Covered |
|--|--|
| VI | Display interrupts by beam line |
| SI | Four controller ports, transfers and polling |
| DI | Disc images, through Starlet |
| EXI | Clock, SRAM, UART and memory cards |
| DSP | Boot handshake, ARAM DMA, audio DMA |
| AI | Streaming sample counter |
| PI, MI, CP, PE | Interrupts, FIFO and write-gather pipe |

**Memory cards.** Slot A holds the save files of a Dolphin GCI folder under the saves directory, shown
to the game as a 16 Mbit flash card that is already unlocked. The SRAM's flash IDs are the ones the
card's serial is derived from, so the card mounts. Changes are written shortly after the last one and
on exit. An older `memcard-a.raw` is imported once and renamed.

**DSP microcode** is recognised by the hash of the uploaded image and run by Starlet. See Starlet's
[DSP microcode](https://github.com/Producdevity/starlet/blob/master/docs/DSP-microcode.md) page.

**Graphics.** Writes to the gather pipe land in the CPU FIFO in guest memory, and also go to Starlet's
decoder while the command processor is linked to that FIFO. Draw-done and token writes raise
pixel-engine interrupts. Copy commands become Starlet display or texture copies, and each video retrace
shows the frame buffer. Texture copies stay on the GPU; `stamp_resident_copies` marks their memory so
that the game's bytes are used once it writes there again. The game's thread decodes and records, and
Starlet's submission thread makes the OpenGL calls.
