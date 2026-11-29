# ARM64 optimization assessment, 2026-11-28

The boards' cores were made faster for the ESP32-P4 (RISC-V, 360 MHz) and
the S3 (Xtensa LX7, 240 MHz): esp32emu's
[assembly assessment](../../esp32emu/docs/assembly-optimization-assessment.md)
and the trials after it. The question here: what could ARM64 work (assembly,
NEON, a translator, the compiler) gain the sdl* machines on the Raspberry
Pi 5 and Apple silicon?

**Answer: nothing a user would notice.** Every machine runs at 1-12% of one
of the Pi 5's four cores, and 13-190 times faster than real time when let
loose (warp). The board work that made the difference there was C, and the
sdl* builds compile those same cores, so they have it already. The most
favourable case for hand-written ARM64 (the ARM2's flags, which are AArch64's
bit for bit) gave +6% on the core's benchmark and +2.2% in the machine. A
profile-guided build gives +4% to +35% throughput with no code changed, but
at real speed that too is invisible.

## Method

- Raspberry Pi 5: Cortex-A76 at 2.4 GHz (ondemand), Ubuntu's kernel 7.0,
  GCC 15.2 and clang 21.1. The default build: GCC `-O2` (RelWithDebInfo).
- Each machine headless (`SDL_VIDEO_DRIVER=offscreen`) in a scratch data
  folder and settings file, on a workload (below): 8 s at real speed (the
  runtime's load figures: whole percents of one core), then 8 s in warp
  (the console's new `warp on`: frames back to back, no sound), its speed
  as the emulated time a second.
- Where the time goes: `perf` needs root on the Pi (`perf_event_paranoid`
  4), so a sampler preloaded into the program
  ([sampler.c](measurements/arm64-2026-11-28/sampler.c)): SIGPROF at 1 kHz
  of CPU time, the thread and the interrupted PC, symbolized with `nm`
  ([report.py](measurements/arm64-2026-11-28/report.py)). Taken in warp.
- Repeatability: the default build measured twice, an hour apart, within
  1-3% everywhere but the A1200 (41-47x: its game's attract mode doesn't
  repeat exactly).

Scripts and results: [measurements/arm64-2026-11-28](measurements/arm64-2026-11-28/)
(`measure.sh`, `vbuild.sh`, `variants.sh`; `base-summary.txt`,
`variants.txt`, `profiles.txt`).

## The machines

"Of a core" is the emulation thread at real speed; warp is how many times
real time it runs. The split is the emulation thread's samples in warp.

| Machine | Workload | Of a core | Warp | Where the time goes |
| --- | --- | --- | --- | --- |
| ZX Spectrum 128 | the tape loader (ROM polling) | 2% | 92x | Z80 66%, ULA and frame 23%, sound 7% |
| Amstrad CPC 6128 | a BASIC loop | 4% | 46x | video 52% (`video_run`, `render_char`, `pixels8`), Z80 40% |
| Commodore 64 | BASIC | 1% | 115x | 6510 32%, SID 27%, VIC-II 25% |
| CoCo 3 | a BASIC loop | 3% | 66x | VDG 53% (`vdg_emit`, `vdg_commit`), 6809 32% |
| Apple IIGS | the Apple IIGS Tour | 3% | 79x | 65C816 40%, its bus 25%, video 7%, IWM 5% |
| MSX2 | a BASIC loop | 1% | 124x | Z80 65%, sound 17% |
| Atari 800XL | a BASIC loop | 4% | 47x | POKEY 39%, 6502 42%, ANTIC/GTIA 16% |
| Atari STE | the GEM desktop | 2% | 76x | memory callbacks 36%, 68000 23% and more in its handlers, YM 11% |
| IBM PC/XT | esp32pc's benchmark floppy | 1% | 190x | 8088 85%, speaker and sound 13% |
| Macintosh Plus | System 7.5.5's Finder | 2% | 119x | 68000 40%, memory 34% |
| Macintosh LC | System 7.5.5's Finder | 3% | 48x | 68020 43%, memory 30% |
| Macintosh LC III | System 7.5.5's Finder, 8 MB | 12% | 13x | 68030 30%, memory and MMU 37% |
| Archimedes A440 | RISC OS 3.11's desktop | 2% | 104x | ARM2 92%, sound 6% |
| Amiga 500 | Kick Off 2's title | 6% | 54x | 68000 55% (`prefetch16` 29%), display 11%, Paula 7% |
| Amiga 1200 | Christmas Breakdown | 3% | 41-47x | 68EC020 20%, display 17%, Paula 14% |

What ARM64 code could take off at real speed, at most:

- **A CPU core twice as fast** (more than hand-written assembly gets an
  interpreter): half the core's share of the column "of a core", 0.2-1.7
  points of a core for every machine but the LC III (about 4).
- **A translator** (as esp32ami's 68EC020 to RISC-V, `jit-design`): 5x on
  the CPU's part would bring the LC III from 12% to about 6%; the others
  have under 3 points to give. On macOS it needs `MAP_JIT`,
  `pthread_jit_write_protect_np()` and `sys_icache_invalidate()`.
- **NEON for video and sound** (the CPC's and CoCo's renderers, the XL's
  POKEY): half of 1-2% of a core.

Apple silicon wasn't measured (no Mac here). Its performance cores run
integer code like this roughly twice as fast as the A76, so the machines
there take less still; Apple's compiler is clang, whose effect on the Pi is
in the next table.

## Compiler variants

Warp throughput against the default build, one machine per CPU core. The
profile-guided build trained on the very workload it was measured on: the
optimistic case.

| Machine | `-mcpu=cortex-a76` | `-O3` | LTO | clang | profile-guided |
| --- | --- | --- | --- | --- | --- |
| ZX (Z80) | -1.7% | -0.7% | +3.7% | -14.7% | +4.1% |
| C64 (6510, VIC-II, SID) | +0.8% | +12.2% | +0.2% | -1.5% | +18.2% |
| CoCo 3 (6809, VDG) | +0.2% | +24.5% | +10.0% | +19.6% | +34.6% |
| IIGS (65C816) | -0.7% | +8.4% | +9.9% | +9.8% | +22.9% |
| PC (8088) | -0.6% | -2.6% | 0% | -2.5% | +11.0% |
| STE (68000) | -0.6% | +12.8% | +4.4% | -6.4% | +8.1% |
| LC III (68030) | +0.8% | -4.3% | +0.7% | -12.1% | +6.1% |
| Archimedes (ARM2) | +0.3% | +0.7% | +0.6% | +4.2% | +11.0% |

(The A1200, measured too, is left out: its spread between two runs of the
same build was larger than any variant's effect.)

- Tuning for the A76 does nothing: GCC's generic ARMv8 code is as good.
- `-O3` helps some cores and costs others (the LC III 4%): no default.
- Profile-guided builds help every core. They need a second build after a
  training run on each machine; worth it only if warp speed (loading, fast
  forward) comes to matter.
- clang is within -15% / +20% of GCC per core: macOS builds are no worse
  off in a way anyone would see.

## A trial: the ARM2's flags from the host's NZCV

[arm2-host-flags.patch](measurements/arm64-2026-11-28/arm2-host-flags.patch)
(esp32emu's `components/arm2/arm2.c`, AArch64 only): ADD, ADC, SUB, SBC,
RSB, RSC, CMP and CMN with S as the host's ADDS/ADCS/SUBS/SBCS, the flags
read back whole with `mrs nzcv` (the ARM2's N Z C V are bits 31-28 of its
PSR, as AArch64's are of NZCV; a subtraction's carry is "no borrow" on
both). The boards' RISC-V version of the same idea was rejected
(esp32arc's `assembly-experiment-2026-11-05.md`): RISC-V has no flags.

- Exact: the core's 190 instruction cases pass; 3,000,000 random
  data-processing instructions (all opcodes, with and without S, immediates,
  shifts by immediates and registers, boundary values, both carries) give
  the same registers and PSR as the portable C
  ([arm2-trace.c](measurements/arm64-2026-11-28/arm2-trace.c)). A planted
  error (the carry-in put into V) changes the trace from its first block
  and fails 6 cases.
- The core's benchmark (`test/bench.c`, 5 runs each, medians): alu +21.7%,
  mem +2.3%, blk -3.1%, mix +4.7%, all +6.1%.
- The Archimedes on RISC OS's desktop: 103.5x to 105.8x real time (+2.2%,
  the same twice).

Not applied: 2% of the Archimedes' 2% of a core, for assembly in a shared
core.

## Recommendations

1. No ARM64 assembly in the cores or the runtime: nothing to gain that
   shows.
2. Leave the compiler settings as they are. A `SDLEMU_PGO` build option
   (train, then rebuild) is the cheapest real gain should warp speed ever
   matter.
3. If one machine is to get faster, the LC III is the only one with
   something to give, and only through a translator; at 12% of a core it
   doesn't need one.

## Found on the way

- sdlgs, sdlpc and sdlami built an image's path as `<folder>/<name>`: an
  image named by its path (the command line, dropped on the window) was
  refused by the IIGS (the Tour wouldn't boot), and the PC and the Amiga
  sorted it into the wrong kind of drive. They use `disks_path()` now.
- The console's `warp [on|off]`: warp without a keyboard.
