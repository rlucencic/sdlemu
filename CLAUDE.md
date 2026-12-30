# sdlemu: the shared runtime for the sdl* emulators

The SDL 3 desktop side of the esp32emu family. The same CMake projects
target Linux arm64 (including Raspberry Pi 5), Linux amd64, macOS arm64 and
(since 2026-12-18) Windows x64 and ARM64 with Visual Studio's C compiler
(cl.exe: "Windows" below). SDL 3.4 or newer.
Users are `sdlzx`, `sdlcpc`, `sdlcbm`, `sdlcoco`, `sdlgs`, `sdlmsx`,
`sdlxl`, `sdlste`, `sdlpc`, `sdlmac`, `sdlmac2`, `sdlmac3`, `sdlarc`,
`sdlami`, `sdlql`, `sdlelectron`, `sdloric`, `sdlcoupe`, `sdlpcw`, `sdltt`
(the Atari TT and Falcon: esp32ste's core with `ST_TT`), and, under
way since 2026-12-04, `sdlsun` (Sun SPARCstation 1) and `sdlsgi` (SGI IRIS
Indigo): their cores are their esp32 siblings' own (`../esp32sun`,
`../esp32sgi`), no esp32emu CPU core. Build the whole matrix for shared
runtime changes.

An SDL machine project compiles its ESP32
sibling's platform-independent core (`../esp32zx/components/zx`) and
esp32emu's CPU cores (`sdlemu_add_cores()`, `../esp32emu/components`), and
its own `src/main.c`: the sibling's `main/main.c` ported (mostly the same
file: keymap, drives, status, console). A fix in a core is a fix for the
boards too; a core change must keep the boards' builds working (esp32emu's
CLAUDE.md: all projects built). sdlemu's interface is esp32emu's
`emu_machine_t` (`include/emu/emu.h`; the desktop additions: `shutdown()`,
`emu_info_t.pictures`), `disks.h`, `json.h` (copied: keep them in step),
plus `settings.h` (NVS's place) and `log.h` (`EMU_LOGx` for `ESP_LOGx`).

## Layout

| Path | What |
|---|---|
| `include/emu/emu.h` | The machine interface and the runtime's API |
| `src/emu.c` | Options, the window and its picture (main thread; a frame's `emu_screen_t.smooth` filters it whatever the machine's scale: sdltt's TT High, 1280 x 960 shrunk into the window), the emulation thread (paced by the clock; sound into an SDL stream after each frame, its rate nudged), holds (`emu_paused()`, the setup screen), input (Ctrl+Alt keys, Ctrl+Cmd on macOS: `HOST_KEYS` in emu_internal.h; HID usages = SDL scancodes, mouse capture; gamepads: the machine's `gamepad()`, else keys, counted with the keyboard's; the console's virtual pads), stats thread, status JSON (the boards' `/api/status` shape) |
| `src/menu.c` | The window's menus (2026-12-17, the user's request): File, View, Command and Disks (`emu_menus[]`, a drive's lines from `disks_name()`), and the bar drawn at the window's top where the system has none (Linux; macOS with `SDLEMU_DRAWN_MENU=1`): 24 points high, the picture and the setup screen below it (`menubar_height()`), a menu down on a click, its item run on the release; the commands are emu.c's (`emu_command()`, `_enabled()`, `_checked()`), the console's `menu <cmd> [drive]` and `click <x> <y>` drive them |
| `src/menu_mac.m` | The same menus on the Mac's menu bar (Cocoa, after SDL's application menu, before its Window menu): items with keys take Ctrl+Cmd+key before the window, run through SDL's events (`emu_command_async()`), ticked and greyed as they open, the Disks menu made again each time (`menuNeedsUpdate:`) |
| `src/ui.c` | The setup screen: SDL drawing on a 1024 x 600 canvas scaled to the window; SDL3_ttf text (Ubuntu or DejaVu font; on macOS Helvetica or Arial) or SDL's 8 x 8 debug font; the choice rows in a box that scrolls (2026-12-22, the user's request: sdlami's rows had squeezed its buttons): 58-pixel rows in 360 pixels, the rows past it reached by the wheel, a scroll bar (drag the thumb, click the track for a page) and Up/Down/Page Up/Page Down/Home/End, eased; a box of few rows doesn't scroll |
| `src/thread.c`, `include/emu/thread.h` | Threads, mutexes and conditions on SDL 3 (no pthreads anywhere: the user's call, 2026-12-18): `emu_mutex_t`/`emu_cond_t` statics made on first use (`EMU_MUTEX_INIT`, as `PTHREAD_MUTEX_INITIALIZER`; SDL's mutexes are recursive), `emu_thread_create()` (8 MB stacks, Linux's default; Windows' is 1 MB) and `emu_thread_start()` (detached); the glue's too |
| `src/net.c`, `include/emu/net.h` | TCP sockets as opaque handles (`emu_socket_t`, -1 none): BSD sockets or Winsock (no `windows.h` in the machines' code), listen (127.0.0.1, or every interface IPv6 and IPv4), accept, send/recv (-2 would block, no SIGPIPE), poll; the web page, the console, the debugger, the QL's and TT's serial lines |
| `src/host.c`, `include/emu/host.h` | The system's side: `emu_home_dir()` (SDL's, '/' on Windows too), `emu_path_absolute()`, `emu_disk_space()`, `emu_rename()` (replacing: Windows' `rename()` doesn't); emu_internal.h's `sys_*()`: the status's facts (model, hostname, addresses, uptime, memory), a thread's CPU time (each thread samples its own), signals, the settings folder's lock (flock, or a lock file's `LockFileEx`), its temporary file |
| `src/emudbg_sdl.c` | esp32emu's emudbg's host side on the two above (in place of its `emudbg_posix.c`) |
| `compat/msvc/` | MSVC builds only: `sdlemu_msvc.h`, forced into every file of a machine (`/FI`): the GNU C the cores share with the boards in MSVC's terms (`__atomic_*` through `_Generic` onto `_Interlocked*` and, on ARM64, `__iso_volatile_*` with `__dmb` barriers; the bit builtins; `__attribute__` and `__extension__` dropped on cl.exe), POSIX names on the CRT's (`strcasecmp`, `localtime_r`, `fseeko`, `mkdir(p, m)`, 64-bit `off_t` and `stat()`/`fstat()` as `_stat64`); `<unistd.h>`, `<strings.h>`, `<dirent.h>`, `<getopt.h>`, `<utime.h>` stand-ins and `posix.c` (clock_gettime, usleep, pread/pwrite, opendir, getopt_long with GNU's permutation, strlcpy); `sdlemu.manifest` (the UTF-8 code page: file names with any letters; long paths) |
| `src/web.c` | The boards' web page (esp32emu's `web/index.html`, built in by `cmake/embed.cmake`) and its API, a thread a connection |
| `src/console.c` | Line commands from stdin and 127.0.0.1:6400 |
| `src/disks.c` | esp32emu's disks.c on the data folder; a name starting with `/` is a path anywhere. The command line's images (2026-12-21) each go into the next drive that takes them (`disks_drive_for_skipping()`: two cartridges on the MSX, two floppies), replacing what `disks_restore()` put back; a file dropped on the window still goes into the first (`disks_drive_for()`) |
| `src/settings.c` | `~/.config/sdlemu/settings.ini`, sections as NVS namespaces |
| `src/png.c` | Screenshots: SDL 3.4's `SDL_SavePNG()` (no libpng since 2026-12-18), RGB565 widened as before (c * 255 / 31: the smoke test's pictures unchanged) |
| `include/emu/nvs.h` | ESP-IDF's NVS calls over the settings file: the esp32* `settings.c` files carry over as they are |
| `cmake/embed.cmake`, `sdlemu_embed()` | A file built in (the web page; a machine's web script: `NAME` and `NAME_SIZE` for `.web_script`, `.web_script_end`) |
| `tools/port_glue.py` | An esp32* project's `main/*.c` into an sdl* project's `src/`: the board APIs replaced (log, NVS, heap_caps, delays, `app_main`), `#if CONFIG_IDF_TARGET_ESP32P4` resolved to the Tab5's branch; then lists what's left |
| `tools/port_finish.py` | The usual hand edits after it (the header, the ROM messages, the SD card's wording, `shutdown()` from `flush()`) |
| `tools/port_rom_store.py` | A `rom_store.c` of the usual shape (a table of names, partitions and sizes) onto `emu_rom_read()` |
| `tools/pi.sh` | Sync to the Pi, build there, run with X forwarding |
| `tools/console.sh` | Console commands to the Pi's emulator |
| `tools/pi.ps1`, `tools/console.ps1` | The same from Windows (PowerShell 7.4+): the trees synced through git, not rsync |
| `tools/capture.sh`, `tools/xwd2png.py` | The forwarded window as a PNG |
| `tools/smoke.py`, `tests/smoke/` | The smoke test (run on the Pi): every machine headless with scratch data and settings, typed into (`T`, `u`), its picture against `tests/smoke/<machine>.png`; `--record` makes those, `--list` says which disk images a test needs (named in `~/sdlemu/smoke.conf`, not in git); `--builds DIR` takes the programs from `ci_build.sh`'s `--out`, `--out DIR` its logs and pictures; one at a time (a lock: a second waits). Since 2026-12-18 the Sun (its PROM on ttya, no framebuffer or network: broken into, Forth typed; only the terminal's last 7 rows compared, the banner's serial and Ethernet address being a new NVRAM's random ones), the SGI (its PROM on LG1: the maintenance menu's command monitor, `hinv`, a line it doesn't know), the TT and the Falcon (TOS 3.06 and 4.04 from the ST's AUTO floppy, its typing): ROMs only; a test whose program isn't built is skipped. Since 2026-12-19 Windows on sdlpc too (`pc-win30` on the AT's 286 at 12 MHz in Standard Mode, `pc-win31` on the 386 in 386 Enhanced Mode with the Video Seven at 1024 x 768 x 256, `pc-wfw` WfW 3.11 on the 486): `win notepad`, lines typed through Windows' keyboard driver, Notepad's About box (3.0's character count, 3.1's mode, the memory free); ~25 s each. Since 2026-12-22 Windows 98 SE (`pc-win98`: Microsoft Networking's logon, the Welcome window closed, winipcfg's NE2000 with its DHCP address, only that window compared: the Active Desktop's wallpaper comes in or not by then), NT 4.0 (`pc-nt4`, the 486) and NT 3.51 (`pc-nt351`, the 386; both at 1024 x 768 x 256, logged on with Ctrl+Alt+Del held, ipconfig in a command prompt, started with the CD-ROM drive empty and the made CD put in afterwards with the console's `F 4 cd.iso`, then `dir d:`; a test's `files` are made disks put in the data folder only), 60-90 s each; their images (`~/sdlemu/pc`) are on the Mac only, as the Windows 95 tests' (the Pi's smoke.conf has DOS and Windows 3.x): skipped in the nightly. The image for `pc-win31` must be set up on a 386: a 286's Setup leaves WIN386.EXE out, and `win` then picks Standard Mode. With the PIC's withdrawn requests undone (esp32pc's CLAUDE.md, Lessons) `pc-wfw` fails: Windows takes no key. And the A5000 (`a5000`, 2026-12-19: sdlarc's ARM3 with its cache, RISC OS 3.11's BASIC as `arc`'s; smoke.conf's `arc-hd`, an IDE disc, which its RISC OS waits for) the A3010 (`a3010`: no disc; pad 0 holds up and fire while BASIC's `SYS "Joystick_Read"` prints &10040: `joystick_basic()`'s `line`) and the A540 (`a540`: 16 MB in four MEMCs, RISC OS 3.11's `OS_ReadMemMapInfo` 32768 x 512; its SCSI card from the data folder's `arc/roms/aka31.rom`, the icon bar's empty :4; no disc) |
| `tools/nightly.sh` | The smoke test every night at 02:30 (the Pi's cron; `--install` puts the line there): its own shallow clones of every repo at GitHub's `main` in `~/sdlemu-nightly` (never the trees `pi.sh` syncs into; sdltt's sibling is esp32ste), every machine built afresh and started (`ci_build.sh --run`), then `smoke.py` on those builds; `--status` shows the last night's report (what changed since the night before, the build table, the smoke test) and the last two weeks' lines; `runs/<date>/` keeps 14 nights' logs and pictures. A failed night opens a GitHub issue (label `nightly`; later failures comment on it, the next night that passes closes it) through `.github/workflows/nightly-report.yml`: the bot opens it, not the Pi's `gh` (the user's account: GitHub tells no one of their own doings), and mentions the owner; the report with the home folder as `~` and `smoke.conf`'s image names as `<image>` (the repo is public); `SDLEMU_NIGHTLY_ISSUE=dry` writes it without sending |
| `tools/ci_build.sh`, `.github/workflows/build.yml` | The build check: every machine configured afresh in a folder of its own (`--out`, default `/tmp/sdlemu-ci`; the projects' `build/` untouched), its warnings counted, then (`--run`) started headless without ROMs and its setup screen taken through the console (`setup-<machine>.png`), `q`; `--clone` fetches the repos missing beside sdlemu. The workflow runs it on GitHub on a push to sdlemu and nightly: Linux x86-64 against SDL 3.4.22 built from source (3.4 the oldest the README claims since 2026-12-18; no SDL3_ttf: the 8 x 8 font), macOS arm64 with Homebrew's SDL 3 and SDL3_ttf, Windows x64 and ARM64 through `win_build.ps1`; `tt` (sdltt, its sibling esp32ste) a machine like the others since 2026-12-19, when its repo went public (from 2026-12-18 only where `../sdltt` was checked out: private, it had broken the first Windows run's clone); the table, commits built and warnings in the run's summary, logs and pictures as artifacts |
| `tools/win_build.ps1` | The build check on Windows (PowerShell 7; 2026-12-18): SDL's VC packages into `.deps` once, each machine with CMake's Visual Studio generator (`-Arch x64|arm64`) into `%TEMP%\sdlemu-win-<arch>`, SDL's DLLs beside it (`sdlemu_runtime_dlls()`); `-Run` starts each headless as `ci_build.sh --run` does, `-Clone` fetches missing repos. The workflow's Windows jobs run it (`windows-latest`, `windows-11-arm`) |
| `tools/ci_docker.sh` | The workflow's Linux job here, in Docker (Ubuntu 24.04, the workflow's packages and SDL from `build.yml`, GCC or `CC=clang`): `ci_build.sh` on the trees beside sdlemu as they are, uncommitted changes too (a workflow or SDL change tried before a push); the image made once (~3 min), then reused; logs and setup screens to `--out` (default `/tmp/sdlemu-ci-docker`) |
| `tools/data_folders.sh` | An old data folder's shared `roms/`, `floppies/`, `disks/`, `atari/` into the machines' own folders, and the CBM's, CoCo's, CPC's and MSX's cartridges into their `roms/` (run on the Pi; `-n` only says) |

## Developing (the user's setup)

- Build locally with CMake and the [desktop dependencies](README.md#building). The
  Pi is also available for native Linux arm64 tests: `robert@robert-pi5`
  over SSH (key auth; `~/Development` with the same layout; gh and GitHub
  over SSH there too). `tools/pi.sh sdlzx build` rsyncs the working trees
  (sdlemu, the project, esp32emu, the esp32 sibling: uncommitted changes
  too, no .git, no build folders) and builds; `tools/pi.sh sdlzx run
  [options]` runs it with its window here (`ssh -C -Y`). The Pi's clones are
  git repos whose working trees rsync overwrites: after a push their files
  already are the pushed ones, only HEAD is behind, and `git pull
  --ff-only` refuses ("local changes would be overwritten", even when the
  same). Instead, in each synced repo there: `git fetch`, then if `git
  merge-base --is-ancestor HEAD origin/main` and `git diff --name-only
  origin/main` lists nothing, `git reset -q origin/main` (HEAD and the
  index moved, no file rewritten: ninja has nothing to do). Files listed
  with `git status` clean: the Pi is only behind (not synced since), and
  `git pull --ff-only` works. Listed and modified: a change the push
  hasn't got (an edit on the Pi, an older sync): look at it first.
- Or from the Mac (`~/Development` there too): `~/.ssh/config` gives
  `robert-pi5` the user `robert` (the Mac's login is another) and
  `XAuthLocation /opt/X11/bin/xauth` (macOS's ssh looks in `/usr/X11R6`);
  XQuartz is the X server (`brew install --cask xquartz`), `pi.sh run`
  starts it and has SDL draw in software. `capture.sh` wants
  `PATH=/opt/X11/bin:$PATH` and Python's PIL there.
- Or on the Linux PC itself (x86-64, Ubuntu 24.04 base, X11 on `:1`):
  SDL 3.4.20 and SDL3_ttf 3.2.2 built into `~/.local/sdl3`
  (`PKG_CONFIG_PATH=~/.local/sdl3/lib/pkgconfig`, `LD_LIBRARY_PATH` to its
  `lib`; sound through PipeWire's PulseAudio), real windows on the user's
  screen, `xdotool` for real keys and the mouse. Its keyboard layout is
  `hr,us` and the machines map US positions: press only keys placed alike
  (letters but Y and Z, digits, Space, Return, cursor keys, modifiers;
  programs through the console's `T`), each held ~80 ms (`xdotool key`'s
  instant taps fall between the machines' keyboard scans: the Electron saw
  3 of 10), and check `xdotool getactivewindow` is the machine's window
  before every key (else they go to the user's editor). 2026-11-30: all 18
  built, windowed, smoke-tested (pixel-identical to the Pi's), real keys,
  keyboard plus pad, the mouse grab and Ctrl+Alt+M all right.
- Or from the Windows PC (`C:\Development`, PowerShell 7, Windows' OpenSSH,
  Git for Windows; its login isn't `robert`: `~/.ssh/config` gives
  `robert-pi5` the user): `tools\pi.ps1 sdlzx build`, `run`, `headless`,
  `shot`, `log`, and `tools\console.ps1 i 'T 10 PRINT 1\n' '@4'` (`@n`
  quoted: PowerShell's splatting). No rsync there, and git checks text
  files out with CRLF (`core.autocrlf`): `pi.ps1` makes each working tree
  a commit (a temporary index, new and uncommitted files too, not the
  ignored ones), pushes it to the Pi's clone (`refs/pi-sync/head`) and
  checks it out there with an index of its own (`.git/pi-sync.index`; the
  Pi's HEAD and index untouched): LF again, the executable bits kept, only
  the changed files rewritten (ninja then has nothing to do), a file
  deleted here deleted there. `run` uses MobaXterm's X server (or VcXsrv,
  started when nothing answers on `localhost:0`) and draws as on the Mac
  (software, no XInput2): 16 pictures a second with the whole border
  changing.
- The data folder (`~/sdlemu` on the Pi; the boards' SD cards the same):
  a folder for each machine, the disk config's `.folder` (`zx cpc cbm coco
  apple2gs msx xl st pc arc amiga ql electron oric coupe pcw`, the three
  Macs sharing `mac`; the PCW has no ROM: its `roms/` stays empty), its
  images in it and its ROMs in its `roms/`
  (`emu_rom_dir()`, made at start; copied from the esp32 projects'
  `roms/`, not in git). Since 2026-11-18
  the cartridges are in `roms/` too (the disk config's `cart_extensions`:
  the CBM's, CoCo's, CPC's and MSX's; `disks_path()` says where a name is,
  the lists show only those a drive `accepts()`, not the ROMs), and the
  ST's AHDI template for new ACSI disks is `st/roms/ahdi.img` (else a
  bootable `st/AHDI.IMG`). Shared folders until 2026-11-17 (`roms/`,
  `floppies/` for the ST, Archimedes and Amiga, `disks/` for the Macs, the
  XL's `atari/`): `tools/data_folders.sh [-n]` moved them (ROMs by name,
  images by type, size and the Amiga's `RDSK` mark; now cartridges into
  `roms/` too), esp32emu's `tools/sd_folders.ps1 [-DryRun] E:\` does an SD
  card.
- Driving it: `tools/console.sh 'i' 'T 10 PRINT 1\n' u @1 's /tmp/x.png'`
  (the machine's picture, then `scp`; `u` waits till the machine has typed
  what `T` gave it, `@n` n seconds), `window /tmp/w.png` (the window as
  drawn, the setup screen too: headless works), `tools/capture.sh
  out.png` (a forwarded window as shown here; xwd), `setup` and `t x y`
  (the setup screen; Start is `t 900 554`, Disks `t 112 554`, the first
  row's buttons at y 167), `warp on|off` (frames back to back: its speed
  in `i` is how many times real time it runs), `pad 0 up a` (the
  console's gamepad 0, SDL's virtual one, plugged in as the next free pad:
  what's named held, the rest let go; `lx=-1 ly=0.5` the stick, `pad 0
  off` unplugs it; `i` lists the pads), `curl
  http://robert-pi5.local:8080/api/status`. `i`'s sound line: the queue
  (~62 ms), the stream's rate correction (the machine's frame-rate offset
  once settled: C64 -0.25%, PAL MSX -0.33%, the XL +0.3%), how often it ran
  dry while playing (0).
- Hearing it without a monitor: the Pi's PipeWire plays into its Dummy
  Output, and `pw-record --target <its id from wpctl status> -P '{
  stream.capture.sink=true }' --rate 48000 --channels 2 --format s16 x.wav`
  records it; a sound's pitch from an FFT (numpy is there), holes as runs
  of exact zero inside it (2026-11-29: all 18 machines measured so).
  On the Linux PC the sink is the user's, other programs playing into it
  too: record the machine's stream alone. `pw-record --target <the
  stream's id>` isn't linked to it: the session manager linked the
  default source instead, the user's **microphone** (2026-12-02). So
  `pw-record --target 0 -P '{ node.name = "arcrec" }' ...` (linked to
  nothing), check `pw-link -l` shows nothing on it, then `pw-link
  sdlarc:output_FL arcrec:input_FL` and the same for FR.
- Debugging: gdb on the Pi, or `gdb-multiarch` here with `target remote |
  ssh robert@robert-pi5 gdbserver - <program>` (`set sysroot target:`); the
  sources are at the same paths on both. The machines' debugger:
  `--debug 6502` and an SSH tunnel.
- Profiling: `perf` needs root on the Pi (`perf_event_paranoid` 4);
  `docs/measurements/arm64-2026-11-28/sampler.c` preloaded instead
  (`LD_PRELOAD`, SIGUSR1 starts it, SIGUSR2 writes the samples) and its
  `report.py`; `measure.sh` there runs each machine on a workload, at real
  speed and in warp. Where the machines stand on the Pi 5 (1-12% of a
  core) and what ARM64 work could gain them: `docs/arm64-assessment-2026-11-28.md`.
- Missing tools that would help (the user may install them): on the Pi
  `xvfb xdotool imagemagick x11-apps valgrind` (a virtual display to test
  in without the user's screen, real keys and clicks), here `imagemagick`
  (`xdotool` here since 2026-11-30).

## Porting a machine (how the 18 went)

1. `git init` an `sdlX` beside the others; `tools/port_glue.py esp32X
   sdlX`, `tools/port_finish.py sdlX/src/main.c esp32X`, and
   `tools/port_rom_store.py esp32X sdlX` (or a `rom_store.c` by hand: the
   Macs, the Archimedes and the Amiga find their ROMs by contents).
2. By hand what's left: memory the boards size by PSRAM or restart into
   (`emu_reboot_into_machine()`: allocate at `start()` instead), FreeRTOS
   tasks (threads, semaphores, mutexes), `esp_timer` (`clock_gettime()`),
   web scripts (`sdlemu_embed()`), Kconfig options (constants with the
   Kconfig defaults), the boards' opcode table copies (the ST's and Macs'
   sizes count 4-byte pointers: pass none).
3. `CMakeLists.txt` from the core's host Makefile: its sources (a
   `file(GLOB ... CONFIGURE_DEPENDS ...)`: the core gains files), include
   folders, defines (`CONFIG_Z80_*`, `M68K_*`: as the sibling's
   `sdkconfig.defaults` sets them, the boards' build) and cores
   (`sdlemu_add_cores()`), zlib where the host build links it.
4. The core's `#ifndef ESP_PLATFORM` parts are its host test build's: they
   are compiled here too and may want symbols the host harness defines
   (esp32gs's `gs_host_*` switches, esp32ami's `ami_host_watch_hit()`):
   defined in the glue as the boards behave. Or they behave as the host
   test wants, not as a machine should: esp32ql's clock counted the
   emulated time (runs repeat), so the core took a define for the boards'
   `time(NULL)` (`QL_WALL_CLOCK`, sdlql's CMakeLists.txt).
5. ROMs to the machine's `~/sdlemu/<folder>/roms` on the Pi (`scp` from
   the esp32 project's `roms/`), `tools/pi.sh sdlX build`, `headless`,
   `console.sh`, `shot`.

## Following the siblings

The cores come along by themselves (compiled from the siblings' trees);
`main/main.c`'s changes don't. Since an sdl* project's last sync with its
sibling: `git -C esp32X diff <base> HEAD -- main/main.c | patch -p2
src/main.c` (2026-11-28: 1-2 rejected hunks of 2-12 a machine, nearly all
the boards' "flash with idf.py flash" ROM messages, which stay the Pi's).
Then by hand: what the hunks that applied bring of the boards (PSRAM
savings, `portMUX`, `esp_timer`, console commands for board-only code,
"SD card" and "the board's" in the texts), `rom_store.c` calls the Pi's
doesn't have (`rom_store_is_rom()`; `rom_store_from_sd()` and
`rom_store_source()`: on the Pi every ROM is from the data folder), and
the build: the Musashi options in `sdkconfig.defaults`, files `-include`d
by the sibling's `CMakeLists.txt`. Build the whole matrix with a fresh
configure (`ssh robert-pi5 Development/sdlemu/tools/ci_build.sh --run`:
~7 minutes on the Pi; on the Linux PC, which has no SDL 3,
`tools/ci_docker.sh --run`, the workflow's Linux job in Docker, ~3 minutes
(snap's Docker sees neither `/tmp` nor hidden folders: the script feeds it
through stdin and stdout); the GitHub workflow does it nightly from the
repos' `main`), look at each machine's card (`curl .../api/status`), and run
the smoke test: `ssh robert-pi5 python3 Development/sdlemu/tools/smoke.py`
(~7 minutes; `smoke.py zx cbm` some; a failed one's pictures and its
differences in red in `/tmp/sdlemu-smoke/out` there). A reference changes
only with a deliberate change to what the machine shows: `--record <it>`,
look at the new picture, commit it. The Pi runs both every night on what
GitHub has (`tools/nightly.sh`): `ssh robert-pi5
Development/sdlemu/tools/nightly.sh --status` says how the last night went
and what had changed since the night before.

The diff from the last follow can't see a change missed before it
(2026-12-02: esp32ste's Floppy row, 11-29, never reached sdlste, whose
follow on 11-30 started after it), and commit dates don't tell the last
sync (many siblings' commits share one rewritten timestamp). To compare a
pair by content: `port_glue.py` and `port_finish.py` on the sibling's
`main/` (as it is, or `git archive <commit> main` of each recent commit)
into a scratch folder, then `diff` with `src/`: the commit whose port
differs least is the sync point (not the newest one: something to follow),
and what's left at the newest is the desktop's own (gamepads,
`shutdown()`, the data folder, pthreads for `portMUX`). That day 17 of
19 were at their sibling's newest `main/`, the Amiga's later ones were
board-only (the JIT, ROMs loaded into the working copies), the ST was
four changes behind. Before the Pi's matrix, sync every project (`for m
in ...; do tools/pi.sh sdl$m sync; done`): `pi.sh` refreshes only the
sibling of the project it syncs, and that day the Pi's matrix had built
18 siblings and esp32emu from older trees. And smoke-test what the matrix
built: `smoke.py --builds /tmp/sdlemu-ci` (as the nightly does), since
without it `smoke.py` runs the projects' `build/` programs, which
`ci_build.sh` never touches: a pass there that day was of older builds.

## The View menu's scale (2026-12-17)

Scale 1x, 2x, 4x, 8x: the window's content is the machine's picture
(`src_w` or `width` x `height`) times that in window points (a Retina
point is 2 x 2 pixels), its pixels square (not the monitor's aspect: the
user's call), plus the drawn bar; `picture_rect()` then draws a whole
number of window pixels a pixel, provided `n >= s_scale * density - 0.01`
(otherwise, e.g. when a high-res mode like TT High 1280 x 960 is shrunk to
fit a Retina display, it fills the window smoothly instead of snapping down
to 1x pixels). The window follows the machine's modes
(`update_picture()` sees a new shape, `apply_scale()` sets the size),
shrunk in its shape to the display's usable area (the window's borders
counted) and moved back onto it. The setup screen gets at least the first
window's size (`size_for_setup()`: its 1024 x 600 canvas is unreadable at
320 x 200), the scale's size again after it. A resize that isn't ours (no
size set, full screen or maximised in the last 1.5 s, and more than 2
points from the size asked) is the user's: the scale goes off and the
picture is fitted in the machine's aspect as before. Settings `window`:
`<program>_scale` (0 off) and `<program>_smooth` (Smooth Picture:
filtered whatever the machine says). Checked headless on the Mac (the
drawn bar on) and the Pi: sdltt at 2x 640 x 424 (ST Low and the bar), 1x
320 x 224, 4x shrunk to the offscreen display's 1024 x 664, TT Medium
chosen in TOS at 1x 640 x 504, the setup screen 960 x 624 and back; the
Disks menu's New Blank Disk and Eject; on the Mac's Retina screen 2x
640 x 400 points (1280 x 800 pixels) for ST Low; every sdl* machine built
and started (`ci_build.sh --run`, 0 new warnings). Not checked by a
script: the Mac's menu bar itself (System Events wants Accessibility
access the shell hasn't got) and Insert...'s file dialog (it would open
on the user's screen): by eye.

## Windows (2026-12-18)

The user's request: every machine on Windows x64 and ARM64 with Visual
Studio's C compiler (cl.exe), not WSL2 or MinGW; SDL 3 instead of pthreads;
SDL 3.4 the minimum (its PNG writer: libpng gone). The same CMake projects
and sources; Windows-only code in `compat/msvc/` and `#ifdef _WIN32` beside
the POSIX code, never instead of it.

- **The cores stay the boards'**: what cl.exe lacks of GNU C comes from the
  forced header (atomics, builtins, attributes) or was made plain C in the
  core with the same machine code on GCC: the five `typeof`s gave their
  anonymous structs a tag (`cbm_hist`, `cpc_asic_dma`, `x86_regs`,
  `mips_quiet`, `i82072_seek`), the Z80's case ranges are `CASE4/8/16`
  runs, the C64's and Coupé's `[a ... b]` initializers spelled out (the
  Coupé's 16 KB of $FF in macros, const: in flash on the boards), the
  ARM2's computed goto a `switch` over the same labels where there's no
  `__GNUC__` (`ARM2_SWITCH`), esp32mac3's statement expression an inline
  function, esp32ste's `#ifdef` inside a macro's arguments two whole calls,
  the IIGS's hex-float table decimal (the same binary32s, checked).
  usernet.c has a Winsock path beside its BSD and lwIP ones (`sock_close`,
  `sock_errno()`, DNS from `GetNetworkParams()`).
- **The machines' builds**: `sdlemu_warnings(<target> [gcc options])` in
  every machine's CMakeLists.txt (MSVC's warnings are sdlemu's: `/W3` and
  the conversions GCC doesn't warn about off), `${SDLEMU_NO_WARNINGS}`,
  `${SDLEMU_FORCE_INCLUDE}`, `${SDLEMU_STRICT_FP}` for `-w`, `-include`,
  `-frounding-math`; `sdlemu_zlib(<target>)` (the system's zlib, else
  1.3.2's sources fetched: the Spectrum's tapes needed it too, they had it
  through libpng); `sdlemu_runtime_dlls(<target>)`. cl.exe gets `/std:c17
  /utf-8 /Zc:preprocessor /experimental:c11atomics` (the Coupé's and
  emu.c's `<stdatomic.h>`; VS 2022 17.5 on), never `/Zc:__STDC__` (the
  CRT's POSIX names go with it).
- **Windows' own**: AltGr is Ctrl + the right Alt, so the window's keys
  take the left Alt only (`HOST_KEYS_HELD()`; the Croatian `\ [ ]` are
  AltGr+Q, F, G); `rename()` doesn't replace (`emu_rename()`); `open()` and
  `fopen()` binary by default (`_set_fmode()` in `sys_init()`); paths with
  '/' throughout (`emu_home_dir()`, the data folder and dropped files
  turned so), absolute with a drive letter (`emu_path_absolute()`); the
  program's name without ".exe" for its settings (`program_name()`); the
  pacing as macOS's (`SDL_DelayPrecise()`); fonts Segoe UI or Arial; a
  console program (logs and the console on the terminal; Explorer opens
  one beside the window).
- **Checked** (2026-12-18): every machine compiled and linked for Windows
  x64 and ARM64 by clang-cl on the Mac against the MSVC CRT and Windows SDK
  (xwin; a scratch toolchain, not in the repo) with GNU C extensions as
  errors, 0 errors and 0 warnings; then GitHub's runners (`windows-latest`
  x64, `windows-11-arm` ARM64) built the 21 public machines with cl.exe
  itself (`win_build.ps1 -Clone -Run`, CMake 4.5's Visual Studio
  generator) and started each headless: its setup screen drawn through the
  console, quit (cl.exe's only warnings `#pragma GCC` and a `uint8_t >> 8`,
  quieted since); macOS (`ci_build.sh --run`) and the Pi built and started
  all 22 (sdltt too). Not yet: a window, keys, sound, ROMs or a disk image
  on a Windows PC (the user's next), the web page through Windows Firewall,
  a real ARM64 Windows machine beyond the runner.

## Lessons

- **In warp the host's network is slow to the guest** (2026-12-22, the
  smoke tests for NT): an idle guest (HLT) runs a thousand times real time
  in warp (NT 3.51 at its logon: 124,707% in `i`, the title bar's wild
  speed), while usernet's replies (DHCP, NetBIOS, DNS) come in the host's
  time: what takes a millisecond here is a second of the guest's, and its
  timers run out and retry. A wait in the machine's time (its speed from
  `i` summed) came out a fifth of a second of host time after NT's logon,
  and Program Manager hadn't come. For a networked guest, wait host
  seconds in warp, as the tests do.
- **The presenter trusted the width `screen_mode()` reported**
  (2026-12-18, found by the TT's new smoke test: `free(): invalid next
  size` 2 runs in 3, the pre-port build too): sdltt's `render_line()`
  draws the frame being emulated at that moment (`tf.width`), and TOS
  changing resolution at boot (in warp) between the two calls wrote
  640-pixel lines into the presenter's 320-pixel rows. gdb and ASan hid it
  (their timing); a preloaded SIGABRT handler's backtrace (`backtrace()`,
  then `addr2line`) named `update_picture()`, and "invalid next size" said
  the buffer freed was the one overrun. Lines are rendered into a line of
  their own (`render_lines()`, 4096 pixels) and the reported width copied:
  a machine racing on its own thread garbles one picture, never memory. The
  same test found `st_type()` searching scancodes below $60 only: the UK
  TOS 3.06's `\` and `|` (the ISO key) never typed (esp32ste's acia.c).
  Every machine read for it (2026-12-18): the ST (320/640, 416/832 with
  its borders open), the TT and the C128 (400/800 on 40/80 DISPLAY) take
  the width live in both calls; the Amiga, Archimedes and PC pin a frame
  at `screen_signature()`, the colour Macs' width is the monitor's (a
  restart to change), the rest never change it. Besides this presenter,
  esp32emu's console screen dump and the debugger's `screen` drew in place
  and got the same line of their own (its `dbg_test` plants such a
  machine: ASan caught the overrun); the boards' presenter always had one
  (1024/1536 pixels).

- **X forwarding carries every changed picture**: a 704 x 600 window over
  `ssh -Y` showed 8 pictures a second with the whole border changing each
  frame, 15 with `-C`; the emulation stays at 100% (it doesn't wait for the
  window). The window thread falls behind, so its copy of the picture is
  old: screenshots come from the machine itself, held between frames
  (`emu_screenshot()`), not from the presenter. The `pictures/s` of `i`
  says how the window keeps up (0 on a still screen: only a changed
  picture is drawn).
- **XQuartz has no GLX for the Pi's Mesa**: forwarded to a Mac, SDL's
  default (OpenGL) renderer ended the program at once (`No matching
  fbConfigs`, then `X_GLXCreateContext` BadValue). `SDL_RENDER_DRIVER=software`
  alone wasn't enough: SDL 3 backs a software window surface with a GL
  texture on X11 too; `SDL_FRAMEBUFFER_ACCELERATION=0` stops that.
  `pi.sh run` sets both when it runs on a Mac.
- **XQuartz's refresh rates are numbers, not rates**: RandR lists its
  modes at 1, 2 ... Hz, and the software renderer's vsync waits one refresh
  a present: a picture a second, and the input read between them came a
  second late (the grabbed mouse "offset from the hand"). No vsync when the
  display's rate is under 20 Hz: 7 pictures a second with the mouse moving.
- **SDL's relative mouse on XQuartz didn't move**: SDL 3.4's XInput2 raw
  motion takes the device's `Rel X`/`Rel Y` axes, which XQuartz's pointer
  declares but whose raw events only carry `Abs X`/`Abs Y`: every delta 0.
  `pi.sh run` sets `SDL_VIDEO_X11_XINPUT2=0`, relative mode is then refused,
  and the runtime grabs by warps (the pointer hidden, put back in the
  window's middle). XQuartz moves and hides the Mac's pointer only while
  it's the active application, and over ssh motion from before a warp
  arrives after the warp's own: motion still nearer where the pointer was
  is skipped, and the warp tried again after 200 ms.
- **SDL's relative mouse on macOS didn't move either** (2026-12-17, SDL
  3.4.22, macOS 27.3, a Magic Mouse): sdltt's Falcon pointer stood still
  while the console's `m` moved it. A bare SDL program counted 1 motion
  event in 8 s of moving in relative mode (its NSEvent deltas, mouse id
  1), then 825 in 8 s grabbing by warps. SDL's Cocoa code looks right
  (`Cocoa_HandleMouseEvent()`: `deltaX`, events outside the content rect
  dropped), so macOS stops sending them or puts them outside the window
  once the cursor is detached; not found among SDL's issues. macOS grabs
  by warps always now (`RELATIVE_MODE` in emu.c; every machine with a
  mouse had it), the Mac's pointer hidden as there.
- **MobaXterm shows its arrow for a blank cursor**: forwarded to Windows,
  the grabbed mouse showed two pointers, the machine's and MobaXterm's.
  Its X server ("Moba/X") draws its arrow for a fully blank cursor
  (`SDL_HideCursor()`'s, `XFixesHideCursor()`'s), but takes a 16 x 16
  colour cursor with one pixel at 1/255 opacity and draws nothing: the
  runtime hides the pointer so while it grabs by warps (measured with
  `GetCursorInfo()` over the window: 199 pixels of arrow, then 0).
- **The setup screen's buttons are where they were last drawn**: clicks
  that come before a redraw (the console's `t`, quick ones) found the old
  page's buttons; a click now lays the page out first when it changed.
- **Typing queues** (2026-11-29): the cores' `X_type()` replaced what
  was still being typed (the ZX, CPC, C64, IIGS, MSX, XL, Amiga; a key held
  then stayed down: the C64's Shift garbled the next line) or dropped the
  new text (the PC, QL, Electron, Oric: a SAVE sent after a line was lost),
  on the boards too; the CoCo's and Archimedes' queued. Each adds to a ring
  now, with an `X_typing()`: `T` lines can go back to back. Typists that
  wait for the machine: the ZX till the ROM has taken each key (FLAGS bit
  5: the 128 editor, busy after ENTER or with a report, took none and the
  next key overwrote it), the XL till the OS empties CH, the PC while 8
  keys wait in the BIOS's buffer, the CoCo and the Oric after ENTER; the
  others' ROMs buffer keys. The Coupé types too (`coupe_type()`, the
  ROM's key tables), and so do the ST (`st_type()`: TOS's own key tables)
  and the Macs (`mac_type()`: the US layout, a key once the Mac has taken
  the last). The console runs one command at a time (stdin's thread and
  each client's); its `u` waits, outside that, till the machine has typed
  (`emu_machine_t.typing`; the boards' console has it too).
- **Headless runs need the whole command line redirected**: `cd dir && nohup
  prog > log &` keeps the SSH session open (the `&&` list's subshell holds
  its output); `(cd dir && exec nohup prog) > log 2>&1 < /dev/null &`
  doesn't (`tools/pi.sh headless`).
- **`pi.sh` needs the Pi's copies to be clones once a repo has a remote**:
  it clones a sibling that's missing, and a plain folder in its place (an
  earlier rsync) made the clone fail and `set -e` stop the script before
  the build: the old program ran and looked like a missing feature. Turn
  such a folder into a clone (`git init`, `remote add`, `fetch`, `reset
  --hard origin/main`: the build folder stays) and check `pi.sh`'s exit
  status, not only its output.
- **README pictures without private paths**: the setup screen and the web
  page show the home folder as `~` (`emu_short_path()`); screenshots go
  from the machine (`s`) or the window (`window`), headless.
- **Key events in one frame**: the IIGS lost Control's key-up when it came
  in the same frame as Reset's (Control stayed down, letters became control
  characters): console keys a frame apart (`@0.3`).
- **Machines running at once share one settings file**: each wrote the
  whole file from its own copy through the same `settings.ini.tmp`, so one
  rename took another's file away ("can't write settings.ini") and the
  last to save undid the others' changes (8 processes setting 200 keys
  each: 2793 of 3200 values lost). A change now reads the file again under
  a lock on its folder (`flock`) and writes through a temporary file of
  its own (`mkstemp`): none lost. Reads come from memory.
- **glibc's `exit()` takes every stdio stream's lock** (2.43, the Pi's):
  the console's stdin thread, blocked in `fgets(stdin)`, held stdin's, so
  a program run with its stdin open (`pi.sh run`: the ssh session's) said
  "bye" and hung there until its ssh ended, the console and web ports
  still held; an idle console client the same. The console reads its
  lines with `read()` now: a thread's blocking read, never through stdio.
  "bye" in the log isn't the end: check the process (`pgrep`).
- **A sibling's new core file broke the build**: the projects globbed their
  sibling's core at configure time, so esp32ami's `wait.c` (2026-11-25)
  never reached sdlami's build folder: `wait_reset` undefined, while a
  fresh configure built it. Every glob (and `sdlemu_add_cores()`'s) has
  `CONFIGURE_DEPENDS` now.
- **Musashi's options are the sibling's, not a copy of them once**:
  esp32ami turned `CONFIG_M68K_PREFETCH` off and `CONFIG_M68K_HOST_LOOP`
  on (mem.c fetching ahead for the 68000 itself, the 68EC020 in its own
  loop); sdlami still had `M68K_PREFETCH`, and built: the 68000 then
  fetched a second word ahead of mem.c's (code that writes just ahead of
  itself runs differently from the boards'). esp32mac3's
  `CONFIG_M68K_NO_BUS_ERRORS` and `-include mac_fetch.h` (25% and 27-37%
  on the LC III) likewise. Compare `sdkconfig.defaults` and the sibling's
  `CMakeLists.txt` when following it.
- Pipewire on the Pi without a monitor plays into `auto_null`: the sound
  runs (the stream is there) but nothing is heard.
- **The screenshots' colours are rounded, the boards' tools' bits
  repeated**: `png.c` widens RGB565 as `c * 255 / 31`, the esp32 host
  tools (esp32ste's `scrollboot.py check`) as bits repeated, so one of
  the STE's greys came out 139 here, 140 there: every pixel of it
  "wrong". Map such a colour before comparing.
- **The Pi's GCC is the newest**: 15.2 there, 14.2 for the boards, 13.3
  on the Linux PC. esp32electron's `keyboard.c` built clean on the boards
  and the host and warned on the Pi (a `maybe-uninitialized` it couldn't
  rule out): build a new port on the Pi before calling it clean.
- **A smoke test's picture must not depend on timing**: its first
  references (2026-11-29) passed against themselves but two were wrong or
  flaky. The Coupé's `k 2c` 8 s after the start sometimes came before the
  ROM took keys, its line 10's "1" left the start-up screen instead, and
  the reference recorded showed only "two" (seen at full size only after
  every run "failed" with both lines right): boot in warp first. The
  Amiga's two lines typed ahead came out in either order (the line's echo
  and the last command's output, its ECHO loaded from the floppy): a line
  at a time; and Ctrl-L cleared the CLI's window but upset the next line
  (`echo "*Ec"` clears it). Look at each recorded reference at its own
  size, and run the suite twice. The pad's checks (2026-11-30) hold a
  joystick only where it has lines of its own: the C64's port 2 and the
  CPC's joystick are keyboard lines (held while typing they type; the
  C64's up with RETURN read as other keys), the CoCo's and IIGS's buttons
  the keyboard's or Apple keys'; and the IIGS's PDL(0) at the end read 2 to
  5, run to run.
- **The sound queue sat low on machines slower than their frame rate**:
  the clock paces frames at the machine's whole `mode.hz`, its own rate
  differs (the C64's 50.125, the PAL MSX's 50.16, the Macs' 60.15: up to a
  third of a percent fewer samples a second), and the stream's rate
  followed the queue's error alone, so the queue settled at half its
  ~60 ms target and the card's pulls (1024 frames at 44.1 kHz: 23 ms)
  emptied it every 2-4 s: holes of 0.5-2.5 ms (the C64 6 in 25 s, the MSX
  7 in 12 s). And the card played from an empty queue: the first quarter
  second after the start (the Mac Plus's startup beep), the setup screen
  or warp had a hole every pull. Now the correction adds the error up too
  (the queue at its target, the correction at the machine's offset) and
  the card waits for a target's worth: at the start, after a pause and
  when it ran dry (a drained SDL stream reports 7 samples, not 0). The
  pitches were right before and after (0.04-0.33% off from the pacing:
  inaudible).
- **A correction pinned at +-1.000% is the machine's own fault**
  (2026-11-30, the first desktop run on x86-64): every machine's settles
  within a third of a percent, the IIGS's stayed at +1.000% and its queue
  grew 3 ms a second (past `target * 8` the runtime clears it: a drop
  every ~3 minutes). Its frames were 1.2% long: esp32gs's `gs_run_frame()`
  carried each 2.8 MHz line's overrun into the next (the machine 1.2% fast,
  541 samples a frame for 533.88). Lines end on the grid now: +0.10%, the
  queue at 63 ms. `i`'s sound line after half a minute says it.
- **Gamepads** (2026-11-30): SDL passes a pad's events on only while a
  window has the keyboard focus (and lets its buttons go when it loses
  it); headless (`offscreen`) has none, so the runtime sets
  `SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS` there. SDL's name for a
  gamepad is its mapping's: the console's two virtual pads both came out
  "console pad 0"; the joystick's name is the device's. And a pad plugged
  in at rest matched the machine's "nothing held" and wasn't sent: the
  IIGS's game port stayed "no joystick" (PDL 255) till the stick moved;
  the first state is sent always now.
- **Incremental builds hide warnings; one SDL setup hides the others'
  paths** (2026-11-30, the build check's first runs): the Pi's builds of
  all 18 said "0 warnings" while esp32ami's `blitter.c` and `floppy.c`
  had an unused variable each, never compiled again since. Clang saw what
  GCC didn't (a counter in `audio_pump()` set and never read). And without
  SDL3_ttf, as on Linux x86-64 against SDL 3.2, the setup screen's key
  hints in SDL's wider 8 x 8 font ran into Disks and Start (now as many
  as fit): no machine here had drawn that font. `ci_build.sh` configures
  afresh, and the workflow builds with Apple clang and without SDL3_ttf.
  GitHub turns a public repo's nightly workflow off after 60 days without
  a commit (the Actions tab turns it on again).
- **The workflow's first run on GitHub failed on both** (2026-11-30):
  SDL's own build stops without X11's or Wayland's headers (the Linux
  runner has neither: the workflow installs X11's). On macOS SDL gives a
  window OpenGL unless told otherwise, and its offscreen driver's OpenGL
  is EGL's, which macOS hasn't got: every headless start ended "no window:
  Could not initialize OpenGL / GLES library". A window SDL can't make as
  asked is made again with no graphics library and the software renderer
  (`open_software_window()`; `SDL_RENDER_DRIVER=nosuch` forces it). And
  esp32ami's host section `jitstate` (2026-11-27) is no Mach-O name
  (`__DATA,jitstate` there): sdlami hadn't built on macOS since. And
  sdlpc's and sdlarc's picture copiers waited on POSIX unnamed
  semaphores, which macOS hasn't got (`sem_init()` deprecated, and it
  fails): their copier thread never started there and the core copied
  each frame in the emulation thread. SDL's semaphores now.

## To do

- A real gamepad (only SDL's virtual ones so far). Keyboard plus pad
  holding one key: checked 2026-11-30 on the Linux PC (xdotool's real
  Space and the console's pad A on the Electron, `INKEY(-99)` down till
  both let go, either order). The boards have no gamepads: esp32emu's USB host would need
  HID gamepad reports parsed (the machines' `gamepad()` hooks would carry
  over).
- Every ESP32 machine has its desktop sibling now, the Amstrad PCW
  (`sdlpcw`, 2026-12-02: its CLAUDE.md says what was checked) the last.
  It boots from disk alone (no ROM): the smoke test makes its own boot
  disk; CP/M Plus 1.4 and Mallard BASIC checked on the Linux PC.

## Working with the user

- Expects changes built and checked on the Pi, then a short report of what
  was verified and what wasn't.
- Commits and pushes only when asked (GitHub over SSH, `main`); the commit
  messages end with the session's `Co-Authored-By` line.
- Keep their private data (network names, addresses, disk images) out of
  anything published.
