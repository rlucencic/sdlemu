<h1 align="center">sdlemu</h1>

<p align="center">
  <b>The shared SDL 3 runtime for the desktop emulators on 64-bit Linux, Apple Silicon macOS and Windows (x64, ARM64).</b><br>
  Used by <a href="https://github.com/rlucencic/sdlzx">sdlzx</a> (ZX Spectrum 128K, +2, +3), <a href="https://github.com/rlucencic/sdlcpc">sdlcpc</a> (Amstrad CPC), <a href="https://github.com/rlucencic/sdlcbm">sdlcbm</a> (Commodore 64, 128), <a href="https://github.com/rlucencic/sdlcoco">sdlcoco</a> (Tandy Color Computer 2, 3), <a href="https://github.com/rlucencic/sdlgs">sdlgs</a> (Apple IIGS), <a href="https://github.com/rlucencic/sdlmsx">sdlmsx</a> (MSX1, MSX2), <a href="https://github.com/rlucencic/sdlxl">sdlxl</a> (Atari 800XL, 130XE), <a href="https://github.com/rlucencic/sdlste">sdlste</a> (Atari STE), <a href="https://github.com/rlucencic/sdltt">sdltt</a> (Atari TT030, Falcon030), <a href="https://github.com/rlucencic/sdlpc">sdlpc</a> (IBM PC/XT, PC/AT, 386, 486), <a href="https://github.com/rlucencic/sdlmac">sdlmac</a> (Macintosh Plus, SE, Classic), <a href="https://github.com/rlucencic/sdlmac2">sdlmac2</a> (Macintosh LC and II), <a href="https://github.com/rlucencic/sdlmac3">sdlmac3</a> (Macintosh LC II and LC III), <a href="https://github.com/rlucencic/sdlarc">sdlarc</a> (Acorn Archimedes), <a href="https://github.com/rlucencic/sdlami">sdlami</a> (Amiga 500, 2000, 600, 1200, 3000, 4000), <a href="https://github.com/rlucencic/sdlql">sdlql</a> (Sinclair QL), <a href="https://github.com/rlucencic/sdlelectron">sdlelectron</a> (Acorn Electron), <a href="https://github.com/rlucencic/sdloric">sdloric</a> (Oric Atmos) <a href="https://github.com/rlucencic/sdlcoupe">sdlcoupe</a> (SAM Coupé), <a href="https://github.com/rlucencic/sdlpcw">sdlpcw</a> (Amstrad PCW 8256–9512+, PCW10), <a href="https://github.com/rlucencic/sdlsun">sdlsun</a> (Sun SPARCstation 1, 2, 20) and <a href="https://github.com/rlucencic/sdlsgi">sdlsgi</a> (SGI IRIS Indigo R3000, R4000).
</p>

<p align="center">
  <img alt="Raspberry Pi 5" src="https://img.shields.io/badge/Raspberry%20Pi-5-c51a4a">
  <img alt="Linux arm64 and amd64" src="https://img.shields.io/badge/Linux-arm64%20%7C%20amd64-333">
  <img alt="macOS arm64" src="https://img.shields.io/badge/macOS-arm64-333">
  <img alt="Windows x64 and ARM64" src="https://img.shields.io/badge/Windows-x64%20%7C%20arm64-333">
  <img alt="SDL 3.4" src="https://img.shields.io/badge/SDL-3.4-1d4ed8">
  <img alt="C" src="https://img.shields.io/badge/C-CMake-555">
  <img alt="MIT licence" src="https://img.shields.io/badge/licence-MIT-green">
  <a href="https://github.com/rlucencic/sdlemu/actions/workflows/build.yml"><img alt="The build check: every machine on Linux x86-64, macOS arm64 and Windows x64 and ARM64" src="https://github.com/rlucencic/sdlemu/actions/workflows/build.yml/badge.svg"></a>
</p>

<p align="center">
  <img alt="The Amiga's setup screen in its window: Model A500 to A1200, Kickstart, chip, slow and fast RAM, video, the sound, Disks and Start" src="docs/images/setup-amiga.png" width="49%">
  <img alt="The PC's setup screen in its window: Machine, Processor with two-line buttons, Coprocessor, Video, Memory, the sound, Disks and Start" src="docs/images/setup-pc.png" width="49%">
  <br>
  <sub>The setup screen in the Amiga's and the PC's windows: each machine's own choices,
  the sound, the drives.</sub>
</p>

sdlemu provides the desktop runtime for Linux arm64 (including Raspberry Pi 5),
Linux amd64, macOS arm64 and Windows x64 and ARM64 (built with Visual Studio's C
compiler). SDL 3 provides a native window, its threads,
sound, the host's keyboard and mouse, a setup screen in the window, a web page for disk
images, a console of line commands, the settings and a data folder for ROMs and disk
images (`~/sdlemu`, on Windows `%USERPROFILE%\sdlemu`: a folder for each machine, its
images in it and its ROMs and cartridges in its `roms/`, e.g. `zx/roms`; the three Macs
share `mac/`).

The machines aren't written again: they are the
[esp32emu](https://github.com/rlucencic/esp32emu) family's. Each sdl project compiles
its esp32 sibling's platform-independent machine core and esp32emu's CPU cores (68000 to
68030, Z80, 6502, 65C816, 6809, ARM2, x86) and plugs them into this runtime through the
same `emu_machine_t` interface they have on the ESP32 boards: one implementation of each
machine for the boards and desktop hosts.

## What it gives a machine

| Part | What |
|---|---|
| `src/emu.c` | The window and the picture (the main thread: scaled to the window in the machine's shape, sharp or smooth, drawn again only when it changed), the emulation thread (one frame at a time, paced by the clock; the sound into an SDL stream, its rate nudged to follow the sound card), holds between frames (`emu_paused()`), keyboard (HID usages, host keys by position) and mouse (captured with a click), the window's own keys, the status |
| `src/ui.c` | The setup screen, as the boards' but drawn with SDL: the machine's choice rows, the sound, the drives and their images, Start / Back / Restart, Reset; shown at start and with Ctrl+Alt+M; SDL3_ttf text (or SDL's own 8 x 8 font) |
| `src/web.c` | The boards' web page (esp32emu's `web/index.html`, built in) and its API: the status, drives, disk images (upload, download, delete, insert, new blank ones), a machine's own script (converters, packers) |
| `src/console.c` | Line commands on the terminal and on `127.0.0.1:6400`: the state, keys and typing (the machine's), drives, screenshots, choices, the setup screen |
| `src/thread.c`, `src/net.c`, `src/host.c` | The system underneath, the same on all three: threads, mutexes and conditions on SDL 3 (`emu/thread.h`), TCP sockets on BSD sockets or Winsock (`emu/net.h`), and the system's facts (disk space, addresses, the settings folder's lock, a file replaced: `emu/host.h`) |
| `compat/msvc/` | Windows only: what Visual Studio's C compiler lacks of the GNU C and POSIX the cores share with the ESP32 boards (`sdlemu_msvc.h` forced into every file: the `__atomic_*` and bit builtins on MSVC's intrinsics, ARM64's ordering too; `<unistd.h>`, `<dirent.h>`, `<getopt.h>` and the like), and the manifest (UTF-8 file names) |
| `src/disks.c`, `src/settings.c` | The data folder's images for the drives, remembered across starts; the settings file, sections as the boards' NVS namespaces (`emu/nvs.h` gives the boards' settings code the NVS calls) |
| esp32emu's `emudbg` | The debugger of the family (`--debug <port>`, the VS Code extension [esp32emu-vscode](https://github.com/rlucencic/esp32emu-vscode)) |
| `tools/` | `pi.sh` (sync to the Pi, build, run there with the window here, or headless), `console.sh`, `capture.sh`; `pi.ps1` and `console.ps1`, the same from Windows; `smoke.py` (every machine started, typed into and its picture compared with `tests/smoke/`) and `nightly.sh` (the build check and the smoke test every night on what GitHub has, from cron); `ci_build.sh` (every machine built afresh and started without ROMs: the build check, also run by GitHub on each push and nightly) and `ci_docker.sh` (its Linux job in Docker, on your own computer); `win_build.ps1` (the same build check on Windows, Visual Studio's compiler, x64 or ARM64); `data_folders.sh` (an old data folder's shared `roms/` and disk folders into the machines' own); and the porting scripts that carry a machine's glue over from its esp32 sibling |

## Building

Install a C compiler, CMake, Ninja, pkg-config and SDL 3.4 or newer (its PNG writer
takes the screenshots). SDL3_ttf is optional. The Spectrum, the Amiga and the Electron
also use zlib.

On Debian or Ubuntu releases with SDL 3.4 packages:

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
                 libsdl3-dev libsdl3-ttf-dev zlib1g-dev
```

On Apple Silicon macOS with Xcode Command Line Tools and Homebrew:

```sh
brew install cmake ninja pkgconf sdl3 sdl3_ttf zlib
```

Build a machine with its siblings cloned side by side:

```sh
git clone https://github.com/rlucencic/esp32emu
git clone https://github.com/rlucencic/sdlemu
git clone https://github.com/rlucencic/esp32zx
git clone https://github.com/rlucencic/sdlzx
cd sdlzx && cmake -S . -B build -G Ninja && cmake --build build
build/sdlzx --help
```

### Windows

Visual Studio 2022 (17.5 or later) or 2026 with "Desktop development with C++" (for
ARM64 programs its "MSVC ARM64 build tools" too), and Git. No WSL or MinGW: the
machines are built by Visual Studio's own C compiler (cl.exe). `tools\win_build.ps1`
(PowerShell 7) downloads SDL's own Windows development packages (SDL 3 and SDL3_ttf,
x64 and ARM64) into `sdlemu\.deps` once, builds each machine afresh with CMake's
Visual Studio generator, and puts SDL's DLLs beside each program:

```powershell
cd C:\Development
git clone https://github.com/rlucencic/esp32emu
git clone https://github.com/rlucencic/sdlemu
git clone https://github.com/rlucencic/esp32zx
git clone https://github.com/rlucencic/sdlzx
sdlemu\tools\win_build.ps1 -Machines zx              # or no -Machines: all of them (-Clone fetches the repos)
& "$env:TEMP\sdlemu-win-x64\sdlzx\Release\sdlzx.exe" --help
```

The Python smoke runner also recognises Visual Studio build directories.
Install NumPy and Pillow in your Python environment and run the following
from the same directory after building the PCW and TT. The Falcon test
requires TOS 4.04. Each test copies its data and uses a private APPDATA
folder under the temporary directory.

```powershell
python sdlemu\tools\smoke.py --builds "$env:TEMP\sdlemu-win-x64" pcw9512plus pcw10 falcondsp
```

These headless tests still need verification on a Windows machine.

`-Arch arm64` builds ARM64 programs (on an x64 PC too), `-Run` starts each one headless
and takes its setup screen, `-Out DIR` puts the builds elsewhere. In Visual Studio
itself, open a machine's folder (File > Open > Folder) with `CMAKE_PREFIX_PATH`
pointing at the two packages in `sdlemu\.deps`.

What's the system's there: the settings in `%APPDATA%\sdlemu\settings.ini`, the data
folder `%USERPROFILE%\sdlemu`, the console on the terminal the program was started
from (a console program) and on 127.0.0.1:6400, and the web page on port 8080 (Windows
Firewall asks once: `--web 0` turns it off). The window's keys are Ctrl and the left
Alt (AltGr, Ctrl and the right Alt to Windows, stays the keyboard's). The menu bar is
the drawn one, as on Linux.

## Using it

A machine project's `CMakeLists.txt`:

```cmake
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../sdlemu sdlemu)
file(GLOB CORE ${CMAKE_CURRENT_LIST_DIR}/../esp32zx/components/zx/*.c)
add_executable(sdlzx src/main.c src/settings.c src/rom_store.c ${CORE})
target_compile_definitions(sdlzx PRIVATE CONFIG_Z80_CONTENTION=1)   # the core's options
sdlemu_add_cores(sdlzx z80 upd765 diskspace)                       # esp32emu's components
sdlemu_embed(sdlzx ${CMAKE_CURRENT_LIST_DIR}/web/script.js zx_js)  # optional: the web page's script
target_link_libraries(sdlzx PRIVATE sdlemu)
```

The machine fills in an `emu_machine_t` (`include/emu/emu.h`), the boards' interface, and
hands it over:

```c
static const emu_machine_t machine = {
    .name = "ZX Spectrum", .short_name = "Spectrum",
    .view_width = 704, .scale = EMU_SCALE_NEAREST,    /* its shape: the width at 600 lines */
    .reserve_memory = reserve_memory, .start = start, .reset = zx_reset, .run_frame = zx_run_frame,
    .screen_mode = screen_mode, .screen_signature = zx_screen_signature,
    .render_line = zx_render_line_rgb565,
    .audio_hz = ZX_AUDIO_HZ, .audio_render = zx_audio_render, ...
    .hid_key = hid_key,                               /* keys by HID usage */
    .gamepad = gamepad,                               /* gamepads as the joystick */
    .choices = choices, .choice_count = 2,            /* the setup screen's rows */
    .disks = &disks,                                  /* drives, image kinds, blank sizes */
    .status = status, .console_command = console_command,
    .typing = zx_typing,                              /* typing under way: the console's u waits */
    .shutdown = shutdown,                             /* flush disk images on shutdown */
};

int main(int argc, char **argv) { return emu_main(&machine, argc, argv); }
```

Every machine takes the same options (`--help`): `-S` to start at once (else the setup
screen first), `--choice LABEL=NAME` for the setup screen's rows, `-f` full screen,
`-s N` the window's size, `--data DIR` (default `~/sdlemu`), `--console PORT`, `--web
PORT` (default 8080; `0` turns it off: the page is open to your network, as the boards'
is), `--debug PORT`, `--no-sound`, and images to insert.

The window's own keys (the machine gets all the others; on Windows the left Alt, so AltGr
types): Ctrl+Alt+M the setup screen,
Ctrl+Alt+F full screen, Ctrl+Alt+G frees the mouse, Ctrl+Alt+W warp speed, Ctrl+Alt+S a
screenshot, Ctrl+Alt+R reset, Ctrl+Alt+Q quit. On macOS they are Ctrl+Cmd instead
(Option is the machines' Alt key there), and Cmd+Q quits: Ctrl+Cmd+Q is macOS's Lock
Screen. The window's title names the setup screen's key, and the way back to the
machine while it's open. Images can be dropped on the window.

The menus (the Mac's menu bar; on Linux and Windows a bar drawn at the window's top): **File**
(Open Data Folder, Exit), **View** (Scale 1x, 2x, 4x, 8x: the machine's own pixels
times that, square, the window following the machine's screen modes and kept for
the next start, Ctrl+Alt+1, 2, 4, 8; Full Screen; Smooth Picture), **Command** (Show
Setup Page, Show Web Page, Reset, Warp Speed, Screenshot, Free the Mouse) and
**Disks** (each drive's image, Insert... through a file dialog, Eject, New Blank
Disk). Dragging the window's size turns the scale off. While the machine has the
mouse, Ctrl+Alt+G frees it to reach the drawn bar.

Gamepads (those SDL knows: most USB and Bluetooth ones, up to four) are the machines'
joysticks: the d-pad or the left stick, A and X fire, B and Y the second button where
there is one, Start Return and Back Space (the XL's START and SELECT). The first one
plugged in is the keyboard's joystick, a second one the other port's (the C64, MSX, XL,
CoCo, ST). The CoCo's and the IIGS's joysticks are analogue: the stick's position. The
Coupé's joystick is its keys 6-0, and the machines without one (the PC, Macs,
Archimedes, QL, Electron, Oric) get keys: the cursor keys, Space, Return, Esc. SDL
passes a pad on while the window has the focus. A pad SDL doesn't know the buttons of
wants a line in `SDL_GAMECONTROLLERCONFIG` (the log names it).

The window can be shown on another computer's X display with `ssh -C -Y <the Pi>`: good
for the setup screen and still pictures, but every changed picture crosses the network
(8 to 15 a second on a home network): for games, a monitor on the Pi.

Existing Pi installations can keep their data and settings. The runtime accepts
`RPI5EMU_HOME` as a fallback for `SDLEMU_HOME`. When no explicit path is set,
it uses an existing `~/rpi5emu` directory if `~/sdlemu` is absent. It also
uses an existing `rpi5emu/settings.ini` under the config directory if
`sdlemu/settings.ini` is absent.

## Limitations

- The machine READMEs describe Pi compatibility checks. On Linux amd64, macOS arm64
  and Windows x64 and ARM64, GitHub builds all 22 machines nightly and starts
  each without its ROMs (sdltt too since 2026-12-19, when its repo went public). Windows
  since 2026-12-18 (cl.exe on x64 and ARM64): not yet run with ROMs, a window or
  sound on a Windows PC. The ZX Spectrum and IBM PC were also run on Linux and macOS
  with console and screenshot smoke tests. Interactive macOS input and audio still need testing.
- Gamepads were tested with SDL's virtual ones (the console's `pad`), not yet with a
  real pad.

## Licence

[MIT](LICENSE). SDL (zlib licence) and SDL_ttf are the system's (on Windows SDL's own
packages, beside each program).
