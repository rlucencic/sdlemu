#!/usr/bin/env python3
"""tools/smoke.py [--record] [--list] [--builds DIR] [--out DIR] [machine ...]: a smoke test of the sdl* machines

Each machine (all, or those named: zx, cpc, ..., or sdlzx, ...) runs from its
build folder without a window or sound, with a data folder and settings of its
own under /tmp/sdlemu-smoke (its ROMs, and the disk images its test needs,
copied from the data folder: ~/sdlemu, or $SDLEMU_HOME; nothing there is
changed), its console on 127.0.0.1:6419, no web page. The test types into it
through the console (T, then u: till it's all typed), takes pictures of the
machine a moment apart and compares them with tests/smoke/<machine>.png: each
pixel as one of the pictures has it (a cursor blinks).

A test that needs a disk image takes its name from <data folder>/smoke.conf,
"pc = <name in pc/>" lines (--list says what each is), and is skipped without
it. The ST's floppy is made here (an AUTO program that echoes the keys; the
TT's and the Falcon's tests take it too), and the PCW's boot disk (a boot
sector that shows the keys that have been down, on 180 KB and 720 KB disks), and the PC's CD (an
ISO 9660 image with a README.TXT, for pc-win95-cd's CD-ROM). The Sun and the SGI need
only their PROMs. On Windows the scratch folder is %TEMP%\\sdlemu-smoke.

  --record      the first picture of each test as its new reference: look at it
  --list        the tests and what they need
  --builds DIR  the programs from DIR/sdl<machine>/sdl<machine> (ci_build.sh's
                --out), not the projects' build folders
  --out DIR     the logs and pictures there
  --help        this

Exit status: the number of tests that failed. Every test's log and pictures,
and a failed one's differences in red: /tmp/sdlemu-smoke/out (or --out). One
smoke test at a time (they share the folder and the port): a second waits.
"""
import tempfile
import os
import shutil
import socket
import struct
import subprocess
import sys
import time

import numpy as np
from PIL import Image

DEV = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
REFS = os.path.join(DEV, "sdlemu", "tests", "smoke")
DATA = os.environ.get("SDLEMU_HOME") or os.path.expanduser("~/sdlemu")
BASE = os.path.join(tempfile.gettempdir(), "sdlemu-smoke") if os.name == "nt" else "/tmp/sdlemu-smoke"
PORT = 6419
SHOTS, SHOT_GAP = 6, 0.15

UPPER = ['T 10 PRINT "ONE"\\n', 'T 20 PRINT "TWO"\\n', "T LIST\\n", "T RUN\\n"]
LOWER = ['T 10 print "one"\\n', 'T 20 print "two"\\n', "T list\\n", "T run\\n"]
BASIC = ["u", "@1"]


def joystick_basic(reading, held, start=True, line=None):
    """UPPER with a line 30 printing the joystick (`reading`; or `line`, the
    whole statement), run with the console's pad 0 holding `held` (its
    Start RUN's Return; start=False: typed, the XL's Start being its START
    key). Machines whose joystick has lines of its own, not the keyboard's
    (the C64's and CPC's would type while it's held)
    """
    run = ["T RUN", "u", f"pad 0 {held} start", "@0.15", f"pad 0 {held}"] if start else ["T RUN\\n"]
    return UPPER[:2] + [f"T 30 {line or 'PRINT ' + reading}\\n", "T LIST\\n", f"pad 0 {held}"] + run + BASIC


# UPPER with RUN's Return the console's pad's B (a machine without
# joysticks: the pad's keys)
PAD_KEYS_RUN = UPPER[:3] + ["T RUN", "u", "pad 0 b", "@0.15", "pad 0"] + BASIC

# Each test: the project, its data folder, setup choices (--choice), disk
# images (smoke.conf's keys; "st-keys", "pcw-keys" the disks made here: MADE), made disks
# put in the data folder only (files: for the console's F to insert), console steps
# ("@n" waits n seconds: in warp, at least n seconds of the machine's time),
# the part of the picture compared (x, y, width, height; None: all), and what
# the images are (--list)
TESTS = [
    dict(name="zx", project="sdlzx", folder="zx",
         steps=["@4", "K 0 1", "k 36", "K 0 0", "k 48", "@1.5"] + joystick_basic("IN 31", "up right a")),
    dict(name="cpc", project="sdlcpc", folder="cpc", steps=["@4"] + LOWER + BASIC),
    dict(name="cbm", project="sdlcbm", folder="cbm", steps=["@5"] + LOWER + BASIC),
    dict(name="coco", project="sdlcoco", folder="coco",
         steps=["@4"] + joystick_basic("JOYSTK(0);JOYSTK(1)", "lx=-1 ly=1")),
    dict(name="gs", project="sdlgs", folder="apple2gs",
         steps=["@4", "K 36 1", "@0.3", "K 7F 1", "@0.3", "K 7F 0", "@0.3", "K 36 0", "@1.5"] + UPPER + BASIC),
    dict(name="msx", project="sdlmsx", folder="msx", steps=["@8"] + joystick_basic("STICK(1);STRIG(1)", "up right a")),
    dict(name="xl", project="sdlxl", folder="xl",
         steps=["@5"] + joystick_basic("STICK(0),STRIG(0)", "up right a", start=False)),
    dict(name="st", project="sdlste", folder="st", choices=["System=0"], images=["st-keys"],
         steps=["@8", "T Hello, World!\\n", "T a=b+c; x<y>z ~|{}[]_@#$%^&*()\\n",
                "T 0123456789 '\"`/?\\\\\\n"] + BASIC),
    dict(name="pc", project="sdlpc", folder="pc", images=["pc"],
         needs={"pc": "a hard disk image FreeDOS boots from to its prompt"},
         steps=["warp on", "@20", "warp off", "@2", "T cls\\n", "T echo one\\n", "T echo two, (three)\\n",
                "T ver\\n", "u", "@3"]),
    # Windows on the AT's 286 (Standard Mode), the 386 (Standard VGA or Enhanced Mode,
    # the Video Seven at 1024 x 768 x 256) and the 486 (WfW 3.11): DOS booted
    # in warp, `win notepad`, typed into Notepad through Windows' own keyboard
    # driver, then Help > About (Alt+H, A): 3.0's counts the characters typed,
    # 3.1's names its mode and the memory free, WfW's the memory (the lines
    # typed below where the box comes: `blank` lines down)
    *[dict(name=name, project="sdlpc", folder="pc", choices=choices, images=[name],
           needs={name: f"a hard disk image of MS-DOS 6.22 and {windows}, booting to the DOS prompt "
                        "with C:\\WINDOWS on the path"},
           steps=["warp on", f"@{boot}", "T win notepad\\n", "@6", "warp off", "@1", "T " + "\\n" * blank,
                  "T Hello, Windows! a=b+c; x<y>z ~|{}[]_@#$%^&*()\\n", "T 0123456789 '\"`/?\\", "u", "@1",
                  "K 38 1", "@0.3", "k 23", "@0.3", "K 38 0", "@0.5", "T a", "u", "@2"])
      for name, windows, boot, blank, choices in (
          ("pc-win30", "Windows 3.0 (VGA)", 10, 19,
           ["Machine=PC/AT", "Processor=80286 12 MHz", "Video=VGA", "Memory=640 KB + 4 MB"]),
          ("pc-win31-vga", "Windows 3.1 Standard Mode (VGA, 640 x 480)", 10, 19, ["Machine=386"]),
          ("pc-win31", "Windows 3.1 set up on the 386 (WIN386.EXE: a 286's Setup leaves it out) with the "
                       "Video Seven driver at 1024 x 768 x 256", 10, 21, ["Machine=386"]),
          ("pc-wfw", "Windows for Workgroups 3.11 (VGA)", 15, 19, ["Machine=486"]),
          ("pc-wfw-v7", "Windows for Workgroups 3.11 with the Video Seven driver at 1024 x 768 x 256 "
                        "(small fonts)", 15, 21, ["Machine=486", "Video=Video 7"]))],
    # Start > Run via Ctrl+Esc and R. Leave the taskbar clock outside
    # the comparison, but include the desktop above the DOS window:
    # BIOS text writes to physical VGA memory used to corrupt those pixels.
    *[dict(name=name, project="sdlpc", folder="pc", images=["pc-win95"],
           choices=["Machine=486", "Video=Video 7"], crop=(0, 0, 1024, 730),
           needs={"pc-win95": "Windows 95 RTM (English), Video Seven 1024 x 768 x 256, "
                              "serial mouse, booting to the desktop with Welcome disabled"},
           steps=["warp on", "@18", "warp off", "@1", "K 1d 1", "@0.2", "k 1", "@0.2", "K 1d 0",
                  "@0.6", "k 13", "@1", "T " + program + "\\n", "u", "@4", *actions])
      for name, program, actions in (
          ("pc-win95", "notepad", ["T Hello, Windows 95!", "u", "@1", "M 0 0 2", "@0.3", "M 0 0 0", "@1"]),
          ("pc-win95-dos", "command", ["T " + "ver\\n" * 8 + "echo 1234567890\\n", "u", "@3"]))],
    # Windows 95's own CD-ROM driver (ESDI_506 and CDFS, no DOS drivers) on
    # the secondary IDE channel: README.TXT from the ISO made here in Notepad
    dict(name="pc-win95-cd", project="sdlpc", folder="pc", images=["pc-win95-cd", "pc-cd"],
         choices=["Machine=486", "Video=Video 7"], crop=(0, 0, 1024, 730),
         needs={"pc-win95-cd": "pc-win95's disk with the secondary IDE controller (170h, IRQ 15) "
                               "added by Add New Hardware while a CD was in, and no DOS CD-ROM drivers"},
         steps=["warp on", "@18", "warp off", "@1", "K 1d 1", "@0.2", "k 1", "@0.2", "K 1d 0",
                "@0.6", "k 13", "@1", "T notepad d:\\readme.txt\\n", "u", "@4"]),
    # The NE2000 (Network=On) on usernet: OSR 2.5's TCP/IP gets its address by
    # DHCP, and winipcfg shows it (192.0.2.15, the gateway .2, the card's MAC)
    dict(name="pc-win95-net", project="sdlpc", folder="pc", images=["pc-win95-net"],
         choices=["Machine=486", "Video=Video 7", "Network=On"], crop=(0, 0, 1024, 730),
         needs={"pc-win95-net": "pc-win95-osr25's disk with the NE2000 added by Add New Hardware (Network on), "
                                "TCP/IP by DHCP, Windows Logon as the primary logon (no logon box)"},
         steps=["warp on", "@25", "warp off", "@2", "K 1d 1", "@0.2", "k 1", "@0.2", "K 1d 0",
                "@0.8", "k 13", "@1.5", "T winipcfg\\n", "u", "@4"]),
    # Windows 95 OSR 2.5 (4.00.950 C with Internet Explorer 4's Active
    # Desktop), set up from its CD through the CD-ROM: the same CD in Notepad
    dict(name="pc-win95-osr25", project="sdlpc", folder="pc", images=["pc-win95-osr25", "pc-cd"],
         choices=["Machine=486", "Video=Video 7"], crop=(0, 0, 1024, 730),
         needs={"pc-win95-osr25": "Windows 95 OSR 2.5 set up from its CD with the CD-ROM ticked, the Video "
                                  "Seven at 1024 x 768 x 256, no DOS CD-ROM drivers, booting to the desktop"},
         steps=["warp on", "@35", "warp off", "@2", "K 1d 1", "@0.2", "k 1", "@0.2", "K 1d 0",
                "@0.8", "k 13", "@1.5", "T notepad d:\\readme.txt\\n", "u", "@4"]),
    # Windows 98 SE on the 486 with 63 MB (memory past 16 MB): Microsoft
    # Networking's logon (Enter: no password), its Welcome window closed
    # (Alt+F4), the NE2000's DHCP address in winipcfg (its list starts at the
    # Dial-Up Adapter's PPP: Shift+Tab, Down)
    dict(name="pc-win98", project="sdlpc", folder="pc", images=["pc-win98"],
         choices=["Machine=486", "Video=Video 7", "Memory=640 KB + 63 MB", "Network=On"],
         crop=(330, 264, 363, 240),
         needs={"pc-win98": "Windows 98 SE set up from its CD on the 486 with 63 MB, the Video Seven at "
                            "1024 x 768 x 256, the NE2000 with TCP/IP by DHCP, booting to the desktop"},
         steps=["warp on", "@40", "warp off", "@1", "k 1c", "@0.5", "warp on", "@30", "warp off", "@2",
                "K 38 1", "@0.3", "k 3e", "@0.3", "K 38 0", "@2", "K 1d 1", "@0.2", "k 1", "@0.2", "K 1d 0",
                "@0.8", "k 13", "@1.5", "T winipcfg\\n", "u", "@4", "K 2a 1", "@0.2", "k 0f", "@0.2", "K 2a 0",
                "@0.5", "k e050", "@2"]),
    dict(name="pc-pentium", project="sdlpc", folder="pc", images=["pc-win98"],
         choices=["Machine=Pentium", "Video=Video 7", "Memory=640 KB + 63 MB", "Network=On"],
         crop=(330, 264, 363, 240),
         needs={"pc-win98": "Windows 98 SE on the Pentium 100 MHz with 63 MB, Video Seven and NE2000"},
         steps=["warp on", "@40", "warp off", "@1", "k 1c", "@0.5", "warp on", "@30", "warp off", "@2",
                "K 38 1", "@0.3", "k 3e", "@0.3", "K 38 0", "@2", "K 1d 1", "@0.2", "k 1", "@0.2", "K 1d 0",
                "@0.8", "k 13", "@1.5", "T winipcfg\\n", "u", "@4", "K 2a 1", "@0.2", "k 0f", "@0.2", "K 2a 0",
                "@0.5", "k e050", "@2"]),
    # Windows NT 4.0 (SP6a) on the 486 and NT 3.51 (SP5) on the 386DX-33 (its
    # Setup's stepping check: TF through REP), both with V7VRAM.SYS at 1024 x
    # 768 x 256 and the NE2000: logged on (Ctrl+Alt+Del held, as NT wants it;
    # Administrator with no password), ipconfig's DHCP address in a command
    # prompt (NT 4.0's from Start > Run after its Welcome window is closed,
    # NT 3.51's from Program Manager's File > Run); started with the CD-ROM
    # drive empty (until 2026-12-22 there was no drive then, and NT's
    # ATAPI.SYS failed to start: "At least one service or driver failed"),
    # the CD made here put in afterwards and listed
    dict(name="pc-nt4", project="sdlpc", folder="pc", images=["pc-nt4"], files=["pc-cd"],
         choices=["Machine=486", "Video=Video 7", "Memory=640 KB + 31 MB", "Network=On"],
         crop=(0, 0, 1024, 730),
         needs={"pc-nt4": "Windows NT 4.0 Workstation SP6a on the 486 with 31 MB, V7VRAM.SYS at 1024 x 768 x "
                          "256, the NE2000 with TCP/IP by DHCP, Administrator with no password"},
         steps=["warp on", "@45", "warp off", "@1", "K 1d 1", "K 38 1", "K e053 1", "@0.5", "K e053 0",
                "K 38 0", "K 1d 0", "@3", "k 1c", "@0.5", "warp on", "@20", "warp off", "@2", "k 1", "@1",
                "K 1d 1", "@0.2", "k 1", "@0.2", "K 1d 0", "@0.8", "k 13", "@1.5", "T cmd\\n", "u", "@3",
                "T ipconfig\\n", "u", "@3", "F 4 cd.iso", "@3", "T dir d:\\n", "u", "@3"]),
    dict(name="pc-nt351", project="sdlpc", folder="pc", images=["pc-nt351"], files=["pc-cd"],
         choices=["Machine=386", "Video=Video 7", "Memory=640 KB + 31 MB", "Network=On"],
         needs={"pc-nt351": "Windows NT 3.51 Workstation SP5 on the 386DX-33 with 31 MB, V7VRAM.SYS at 1024 x "
                            "768 x 256, the NE2000 with TCP/IP by DHCP, Administrator with no password"},
         steps=["warp on", "@35", "warp off", "@1", "K 1d 1", "K 38 1", "K e053 1", "@0.5", "K e053 0",
                "K 38 0", "K 1d 0", "@3", "k 1c", "@0.5", "warp on", "@15", "warp off", "@2",
                "K 38 1", "@0.3", "k 21", "@0.3", "K 38 0", "@1", "k 13", "@2", "T cmd\\n", "u", "@4",
                "T ipconfig\\n", "u", "@3", "F 4 cd.iso", "@3", "T dir d:\\n", "u", "@4"]),
    dict(name="mac", project="sdlmac", folder="mac", images=["mac"], crop=(300, 25, 212, 60),
         needs={"mac": "a hard disk image of System 7.5.5 (the Plus boots it to the Finder)"},
         steps=["warp on", "@40", "warp off", "@2", "k 24", "@1.5", "T Hi, World! (a+b)*c {x}~42", "u", "@1"]),
    dict(name="mac2", project="sdlmac2", folder="mac", choices=["Memory=3"], images=["mac2"],
         crop=(420, 30, 220, 50),
         needs={"mac2": "a hard disk image of Mac OS 7.6.1 (the LC boots it to the Finder)"},
         steps=["warp on", "@30", "warp off", "@2", "k 24", "@1.5", "T Hi, World! (a+b)*c {x}~42", "u", "@1"]),
    dict(name="mac3", project="sdlmac3", folder="mac", images=["mac3"], crop=(420, 30, 220, 50),
         needs={"mac3": "a hard disk image of Mac OS 7.6.1 (the LC III boots it to the Finder)"},
         steps=["warp on", "@30", "warp off", "@2", "k 24", "@1.5", "T Hi, World! (a+b)*c {x}~42", "u", "@1"]),
    dict(name="arc", project="sdlarc", folder="arc",
         steps=["warp on", "@15", "warp off", "@1", "k 0c", "@1", "T basic\\n"] + UPPER + BASIC),
    # The A5000: an ARM3 with its cache (RISC OS 3.11 turns it on), the
    # 82C710's IDE disc its CMOS names (without one RISC OS waits for it)
    dict(name="a5000", project="sdlarc", folder="arc", choices=["Model=A5000", "Memory=4 MB"], images=["arc-hd"],
         needs={"arc-hd": "an IDE hard disc image (.hdf), blank or not: the A5000's RISC OS 3.11 waits for the "
                          "disc its CMOS names"},
         steps=["warp on", "@20", "warp off", "@1", "k 0c", "@1", "T basic\\n"] + UPPER + BASIC),
    # The A3010: its joysticks on the IOEB through RISC OS 3.11's Joystick
    # module (pad 0's up and fire: &10040), a TV's 640 x 256 desktop, no disc
    # The A540: an ARM3 at 26 MHz, four MEMCs for its 16 MB (RISC OS 3.11
    # counts their pages: OS_ReadMemMapInfo), its SCSI card (aka35.rom in
    # the data folder's arc/roms: the icon bar's SCSI :4 and CDFS :0), no disc
    dict(name="a540", project="sdlarc", folder="arc", choices=["Model=A540", "Memory=16 MB"],
         steps=["warp on", "@15", "warp off", "@1", "k 0c", "@1", "T basic\\n"] + UPPER[:2] +
               ['T 30 SYS "OS_ReadMemMapInfo" TO P%,N%:PRINT P%;" x ";N%;" = ";P%*N%/1024;"K"\\n', "T LIST\\n",
                "T RUN\\n"] + BASIC),
    # The A3020: ARM250 at 12 MHz, 82C711 IDE hard disc (:4), 640 x 480 desktop
    dict(name="a3020", project="sdlarc", folder="arc", choices=["Model=A3020 / A4000", "Memory=4 MB"],
         images=["arc-hd"],
         needs={"arc-hd": "an IDE hard disc image (.hdf), blank or not: the A3020's RISC OS 3.11 mounts :4"},
         steps=["warp on", "@18", "warp off", "@1", "k 0c", "@1", "T cat :4\\n", "u", "@1", "T basic\\n"]
               + UPPER + BASIC),
    # Arthur 1.20 on the A440: boots to the blue desktop
    dict(name="arthur", project="sdlarc", folder="arc", choices=["Model=A440", "System=Arthur", "Memory=4 MB"],
         steps=["warp on", "@12", "warp off", "@1"]),
    dict(name="a3010", project="sdlarc", folder="arc", choices=["Model=A3010", "Memory=1 MB"],
         steps=["warp on", "@15", "warp off", "@1", "k 0c", "@1", "T basic\\n"] +
               joystick_basic(None, "up a", line='SYS "Joystick_Read",0 TO J%:PRINT ~J%')),
    # Acorn RiscPC 600 / 700 (ARM610/710 + IOMD + VIDC20): boots straight to RISC OS 3.50/3.60/3.71 Desktop
    dict(name="riscpc", project="sdlarc", folder="arc", choices=["Model=RiscPC 600"],
         steps=["warp on", "@10", "warp off", "@1"]),
    # Acorn RiscPC with SMC FDC37C665GT IDE hard disc (:4): F12 CLI, IDE read/write/readback
    dict(name="riscpc-ide", project="sdlarc", folder="arc", choices=["Model=RiscPC 600"],
         images=["arc-hd"],
         needs={"arc-hd": "an IDE hard disc image (.hdf) mounted as ADFS::IDEDisc4"},
         steps=["warp on", "@10", "warp off", "@1", "k 45", "@0.5",
                "T cat :4\\n", "@0.5",
                "T save :4.SMOKE 8000 +10\\n", "@0.5",
                "T cat :4\\n", "@0.5"]),
    dict(name="ami", project="sdlami", folder="amiga", images=["amiga"],
         needs={"amiga": "Workbench 1.3's disk (the A500 boots it; Ctrl-D breaks its startup into the CLI)"},
         # Ctrl-D a few times once the CLI's window is there; the script takes
         # it between commands (after StartupII's Wait), so time in warp; then
         # ESC c clears the window (*E in AmigaDOS's quotes; Ctrl-L cleared it
         # but upset the next line)
         steps=["@10"] + ["K 63 1", "@0.2", "k 22", "@0.2", "K 63 0", "@3"] * 4
         # (a line at a time: typed ahead, a line's echo and the last
         # command's output, its ECHO loaded from the floppy, came in either
         # order)
         + ["warp on", "@20", "warp off", "@1", 'T echo "*Ec"\\n', "u", "@3",
            "T echo one\\n", "u", "@3", 'T echo "two, (three)"\\n', "u", "@3"]),
    # The A3000: 68030 + 68882, 2 MB chip, 16 MB motherboard fast + 64 MB Z3
    # fast RAM, Kickstart 3.1 (40.68), Workbench 3.1 Shell (`cpu` and `avail`)
    dict(name="a3000", project="sdlami", folder="amiga",
         choices=["Model=A3000", "Kickstart=3.1", "Chip RAM=2 MB", "Fast RAM=16 MB", "Z3 Fast RAM=64 MB"],
         images=["amiga-wb31"],
         needs={"amiga-wb31": "Workbench 3.1's disk (the A3000 boots it to Workbench)"},
         steps=["warp on", "@12", "warp off", "@1", "K 67 1", "@0.2", "k 12", "@0.2", "K 67 0", "@1",
                "T newshell\\n", "u", "@2", "T cpu\\n", "u", "@1", "T avail\\n", "u", "@1"]),
    # The A4000: 68040 + FPU, AGA, 2 MB chip, 16 MB motherboard fast + 64 MB
    # Z3 fast RAM, Kickstart 3.1 (40.68), Workbench 3.1 Shell (`cpu` and `avail`)
    dict(name="a4000", project="sdlami", folder="amiga",
         choices=["Model=A4000", "Kickstart=3.1", "Chip RAM=2 MB", "Fast RAM=16 MB", "Z3 Fast RAM=64 MB"],
         images=["amiga-wb31"],
         needs={"amiga-wb31": "Workbench 3.1's disk (the A4000 boots it to Workbench)"},
         steps=["warp on", "@12", "warp off", "@1", "K 67 1", "@0.2", "k 12", "@0.2", "K 67 0", "@1",
                "T newshell\\n", "u", "@2", "T cpu\\n", "u", "@1", "T avail\\n", "u", "@1"]),
    dict(name="ql", project="sdlql", folder="ql",
         steps=["warp on", "@16", "warp off", "k 57", "@3"] + UPPER + ["u", "@2"]),
    dict(name="electron", project="sdlelectron", folder="electron", steps=["@4"] + PAD_KEYS_RUN),
    dict(name="oric", project="sdloric", folder="oric", steps=["@4"] + UPPER + BASIC),
    # The first key dismisses the ROM banner. Queue Return through the
    # guest frame clock so a busy host cannot lose a wall-clock key tap.
    # A second Return leaves a clean prompt before line 10.
    dict(name="coupe", project="sdlcoupe", folder="coupe",
         steps=["warp on", "@12", "warp off", "@1", "T \\n", "u", "@1", "T \\n", "u", "@1"] + LOWER + BASIC),
    # No ROM and no BASIC: its boot disk's grid of the keys that have been
    # down (pcw_disk()), typed into, then the pad's up and A (its keys: the
    # cursor key and Space, which the text hasn't)
    # The first three rows accumulate X, Y and pressed button bits.
    dict(name="pcw9512plus", project="sdlpcw", folder="pcw", choices=["Model=9512+"],
         images=["pcw-daisy"], steps=["@2", "M 85 -86 4", "@0.3", "M 0 0 0", "@0.3"]),
    dict(name="pcw10", project="sdlpcw", folder="pcw", choices=["Model=PCW10"],
         images=["pcw-amx"], steps=["@2", "M -86 85 3", "@0.3", "M 0 0 0", "@0.3"]),
    *[dict(name=name, project="sdlpcw", folder="pcw", images=[image], choices=choices,
           steps=["@2", "T Hello,PCW!\\n", "u", "pad 0 up a", "@0.3", "pad 0", "@0.5"])
      for name, image, choices in (
          ("pcw", "pcw-keys", []),
          ("pcw-gotek", "pcw-wide", ["Model=8256", "Drive A=80-track (Gotek)"]))],
    # The SPARCstation's PROM on ttya (no framebuffer, no network: it tries
    # the network's boot for ever), broken into (B: its old monitor), n for
    # the Forth monitor (the first line after it is lost: a blank one), then
    # a sum, a line of text and the PROM's version. A new NVRAM's banner has
    # a random serial and Ethernet address, so only the last 7 of the
    # terminal's 34 rows are compared (80 x 34 of 12 x 22, centred): the
    # screen is full by then and scrolls, the blank lines first making sure
    dict(name="sun", project="sdlsun", folder="sun", choices=["Framebuffer=0", "Network=0"],
         crop=(96, 76 + 27 * 22, 960, 7 * 22),
         steps=["warp on", "@8", "warp off", "B", "@1", "T n", "@1", "T \\n", "u", "@1"]
         + ["T \\n", "u"] * 6
         + ["T 3 4 + .\\n", "u", "T .( Hello, World! a+b*c {x}~42) cr\\n", "u", "T .version\\n", "u", "@1.5"]),
    # The Indigo's PROM on LG1 (no disk: "Unable to boot" once its
    # diagnostics and chime are done, ~31 s of its time), its maintenance
    # menu's command monitor (5), hinv, and a line it doesn't know, typed on
    # the Indigo's keyboard
    dict(name="sgi", project="sdlsgi", folder="sgi", choices=["Network=0"],
         steps=["warp on", "@40", "warp off", "@1", "T \\n", "u", "@3", "T 5\\n", "u", "@3", "T hinv\\n", "u",
                "@2", "T a+b*c {x}~42 (one, two)\\n", "u", "@2"]),
    # IP20 4.0.5D on the serial terminal. hinv reports the 50 MHz SysAD clock. Only compare the monitor output
    # because the earlier diagnostics include the board's Ethernet address.
    dict(name="ip20", project="sdlsgi", folder="sgi", rom="ip20prom.bin",
         crop=(24, 558, 976, 176),
         choices=["Model=1", "Graphics=0", "Network=0"],
         steps=["warp on", "@12", "T \\n", "u", "@2", "T 5\\n", "u", "@2", "T hinv\\n", "u", "@2"]),
    dict(name="indy", project="sdlsgi", folder="sgi", rom="ip24prom.bin",
         choices=["Model=2", "Graphics=0", "Network=0"],
         steps=["warp on", "@6", "warp off", "@1", "T \\n", "u", "@2", "T 5\\n", "u", "@2", "T hinv\\n", "u", "@2"]),
    dict(name="indy-gfx", project="sdlsgi", folder="sgi", rom="ip24prom.bin",
         choices=["Model=2", "Graphics=1", "Network=0"],
         steps=["warp on", "@6", "warp off", "@1", "T \\n", "u", "@3", "T 5\\n", "u", "@3",
                "T hinv\\n", "u", "@2", "T a+b*c {x}~42 (one, two)\\n", "u", "@2"]),
    # The TT's TOS 3.06 and the Falcon's TOS 4.04 from the ST's floppy (its
    # AUTO program echoes the keys), typed through TOS's own key tables
    dict(name="tt", project="sdltt", folder="tt", images=["st-keys"],
         steps=["warp on", "@18", "warp off", "@1", "T Hello, World!\\n", "T a=b+c; x<y>z ~|{}[]_@#$%^&*()\\n",
                "T 0123456789 '\"`/?\\\\\\n"] + BASIC),
    dict(name="falcondsp", project="sdltt", folder="tt", choices=["Model=1"], images=["falcon-dsp"],
         steps=["warp on", "@8", "warp off", "@1"]),
    dict(name="falcon", project="sdltt", folder="tt", choices=["Model=1"], images=["st-keys"],
         steps=["warp on", "@20", "warp off", "@1", "T Hello, World!\\n", "T a=b+c; x<y>z ~|{}[]_@#$%^&*()\\n",
                "T 0123456789 '\"`/?\\\\\\n"] + BASIC),
]

# The ST's AUTO program: prints "keys:", then echoes every key (Cconin), a
# line feed after Return
KEYS_PRG = struct.pack(">HIIIIIIH", 0x601A, 0x30, 0, 0, 0, 0, 0, 0) + bytes.fromhex(
    "487A0026" "3F3C0009" "4E41" "5C8F"         # Cconws("keys:\r\n")
    "3F3C0001" "4E41" "548F"                    # loop: Cconin()
    "0C00000D" "66F2"                           # not Return: loop
    "3F3C000A" "3F3C0002" "4E41" "588F" "60E4"  # Cconout('\n'), loop
) + b"keys:\r\n\0" + b"\0\0\0\0"


def dsp_floppy(path):
    """TOS boots a DSP56001 program and reads its host transmit register via XBIOS."""
    # MOVEP #$654321,X:$FFEB then JMP 2. PC-relative addressing throughout.
    dsp = bytes.fromhex("08F4AB 654321 0C0002")
    code = bytearray.fromhex(
        "4267 2F3C00000003 487A0000 3F3C006E 4E4E 4FEF000C"  # Dsp_ExecBoot
        "2F3C00000001 487A0000 42A7 42A7 3F3C0062 4E4E 4FEF0012"  # Dsp_BlkUnpacked
        "203A0000 0C8000654321 660C"                          # compare received long
        "487A0000 3F3C0009 4E41 60FE"                         # Cconws, stay there
        "487A0000 3F3C0009 4E41 60FE")
    reply = len(code)
    code += bytes(4)
    program = len(code)
    code += dsp
    ok = len(code)
    code += b"DSP56001: received $654321\r\n\0"
    fail = len(code)
    code += b"DSP transfer failed\r\n\0"
    for offset, target in [(10, program), (30, reply), (48, reply), (60, ok), (72, fail)]:
        struct.pack_into(">h", code, offset, target - offset)
    st_floppy(path, struct.pack(">HIIIIIIH", 0x601A, len(code), 0, 0, 0, 0, 0, 1) + code)


def st_floppy(path, program=KEYS_PRG):
    """A 720 KB FAT12 floppy with AUTO\\KEYS.PRG"""
    img = bytearray(737280)
    img[0:2] = b"\x60\x38"
    img[2:8] = b"SMOKE "
    struct.pack_into("<HBHBHHBHHHH", img, 11, 512, 2, 1, 2, 112, 1440, 0xF9, 3, 9, 2, 0)
    for fat in (1, 4):                          # entries 0-3: media, end, AUTO's and KEYS.PRG's clusters
        img[fat * 512:fat * 512 + 6] = b"\xF9\xFF\xFF\xFF\xFF\xFF"
    date = (2026 - 1980) << 9 | 11 << 5 | 29

    def entry(at, name, attr, cluster, size):
        struct.pack_into("<11sB10xHHHI", img, at, name, attr, 0, date, cluster, size)

    entry(7 * 512, b"AUTO       ", 0x10, 2, 0)    # the root directory (sectors 7-13)
    entry(14 * 512, b".          ", 0x10, 2, 0)   # AUTO (cluster 2: sectors 14-15)
    entry(14 * 512 + 32, b"..         ", 0x10, 0, 0)
    entry(14 * 512 + 64, b"KEYS    PRG", 0x20, 3, len(program))
    img[16 * 512:16 * 512 + len(program)] = program   # cluster 3
    with open(path, "wb") as f:
        f.write(img)


# The PCW's boot program (F010h on, after the boot sector's 16-byte format
# record): the screen's 22 text rows from block 2, the keyboard's 11 bytes
# (3FF0h of block 3: FFF0h) ORed into those seen, drawn as a grid, a row a
# byte, bit 0 leftmost: a cell filled for a key that has been down, a line
# under each. Its Roller-RAM at 4000h, a blank line at 4200h for the
# screen's last 10 rows, the keys seen at 4600h
PCW_BOOT = bytes.fromhex(
    "F3"                                # di
    "21008011018001FF3F3600EDB0"        # block 2 (8000h), the picture: cleared
    "21004211014201FF043600EDB0"        # 4200h-46FFh, the blank line and the keys seen: cleared
    "DD2100402100400E16"                # IX the Roller-RAM, HL a row's word (block 2), 22 rows
    "06081E00"                          # row: 8 lines, s = 0
    "7DB3DD7700DD7401DD23DD231C10F1"    # a line's word: the row's | s
    "116801190D20E6"                    # the next row 360 words on
    "0E0A"                              # 10 rows more, blank: 4200h + s (2100h | s)
    "06081E00"
    "7BDD7700DD360121DD23DD231C10F1"
    "0D20EA"
    "3E20D3F5AFD3F63E40D3F73E07D3F8"    # Roller-RAM at block 1, line 0 first, shown, video on
    "21F0FF110046060B"                  # main: the keyboard's 11 bytes ORed into those seen
    "1AB612231310F9"
    "DD2100462120800E0B"                # IX those seen, HL the first cell (row 0, column 4), 11 rows
    "E5DD56000608"                      # a row: a byte's 8 bits, bit 0 first
    "C5CB3A9F5F0602"                    # a cell: 2 columns, FFh if the bit is set
    "0E07"
    "73230D20FB"
    "36FF2310F4"                        # each column's last line FFh: the line under it
    "01100009C110E6"                    # the next cell 4 columns on
    "E111A00519DD230D20D6"              # two rows down
    "18BC")                             # main again


def amx_disk(path, daisy=False):
    # Reuse the grid renderer. The Z80 accumulates counter bits and
    # active-low button presses into its first three rows.
    start = PCW_BOOT.index(bytes.fromhex("21F0FF110046060B"))
    draw = PCW_BOOT.index(bytes.fromhex("DD2100462120800E0B"))
    poll = bytes.fromhex("210046 DBA0 B6 77 23 DBA1 B6 77 23 DBA2 2F B6 77")
    loop = poll + PCW_BOOT[draw:-2]
    program = PCW_BOOT[:start] + loop + bytes([0x18, (-len(loop) - 2) & 255])
    pcw_disk(path, program, 1 if daisy else 255)


def pcw_disk(path, program=PCW_BOOT, checksum=255, wide=False):
    """Bootable 180 KB CF2 or double-sided 720 KB CF2DD in standard DSK format."""
    cylinders, sides = (80, 2) if wide else (40, 1)
    boot = bytearray(512)
    boot[:10] = bytes([3, 0x81, 80, 9, 2, 1, 4, 4, 0x2A, 0x52] if wide else
                      [0, 0, 40, 9, 2, 1, 3, 2, 0x2A, 0x52])
    boot[16:16 + len(program)] = program
    boot[511] = (checksum - sum(boot[:511])) & 0xFF
    img = bytearray(256)
    img[0:34] = b"MV - CPCEMU Disk-File\r\nDisk-Info\r\n"
    img[0x30], img[0x31] = cylinders, sides
    struct.pack_into("<H", img, 0x32, 256 + 9 * 512)
    for index in range(cylinders * sides):
        c, side = divmod(index, sides)
        track = bytearray(256)
        track[0x11] = side
        track[0:12] = b"Track-Info\r\n"
        track[0x10], track[0x14], track[0x15], track[0x16], track[0x17] = c, 2, 9, 0x4E, 0xE5
        for i in range(9):
            track[0x18 + i * 8:0x1C + i * 8] = bytes([c, side, i + 1, 2])
        img += track + (boot if index == 0 else b"") + b"\xE5" * (9 * 512 - (512 if index == 0 else 0))
    with open(path, "wb") as f:
        f.write(img)


# The PC's CD: README.TXT, 120 numbered lines over three sectors
CD_TEXT = "".join(f"Line {n:03}: sdlpc's ATAPI CD-ROM, read by Windows 95's own driver\r\n"
                  for n in range(1, 121)).encode()


def iso_image(path, files=(("README.TXT", CD_TEXT),), label="SDLPC_CD"):
    """An ISO 9660 data CD (level 1, the root directory only, fixed dates)."""
    def both16(n):
        return struct.pack("<H", n) + struct.pack(">H", n)

    def both32(n):
        return struct.pack("<I", n) + struct.pack(">I", n)

    def record(name, sector, size, flags):
        r = bytes([0, 0]) + both32(sector) + both32(size) + bytes([126, 12, 21, 12, 0, 0, 0, flags, 0, 0])
        r += both16(1) + bytes([len(name)]) + name
        r += b"\0" * (len(r) & 1)
        return bytes([len(r)]) + r[1:]

    root, first = 20, 21                # 16 system sectors, the descriptors, two path tables
    sectors, extents = first, []
    for _, data in files:
        extents.append(sectors)
        sectors += (len(data) + 2047) // 2048
    directory = record(b"\0", root, 2048, 2) + record(b"\1", root, 2048, 2)
    for (name, data), at in zip(files, extents):
        directory += record(name.encode() + b";1", at, len(data), 0)
    date = b"2026122112000000\0"
    pvd = bytes([1]) + b"CD001" + bytes([1, 0]) + b" " * 32 + label.encode().ljust(32) + bytes(8)
    pvd += both32(sectors) + bytes(32) + both16(1) + both16(1) + both16(2048) + both32(10)
    pvd += struct.pack("<I", 18) + bytes(4) + struct.pack(">I", 19) + bytes(4)
    pvd += record(b"\0", root, 2048, 2) + b" " * (128 * 4 + 37 * 3) + date * 2 + b"0" * 16 + b"\0" + date
    pvd += bytes([1, 0])
    image = bytearray(sectors * 2048)
    image[16 * 2048:16 * 2048 + len(pvd)] = pvd
    image[17 * 2048:17 * 2048 + 7] = bytes([255]) + b"CD001" + bytes([1])
    image[18 * 2048:18 * 2048 + 10] = bytes([1, 0]) + struct.pack("<IH", root, 1) + bytes(2)
    image[19 * 2048:19 * 2048 + 10] = bytes([1, 0]) + struct.pack(">IH", root, 1) + bytes(2)
    image[root * 2048:root * 2048 + len(directory)] = directory
    for (_, data), at in zip(files, extents):
        image[at * 2048:at * 2048 + len(data)] = data
    with open(path, "wb") as f:
        f.write(image)


# The disks made here: their file names and makers
MADE = {"pcw-wide": ("gotek.dsk", lambda p: pcw_disk(p, wide=True)), "pc-cd": ("cd.iso", iso_image),
        "pcw-amx": ("amx.dsk", amx_disk), "pcw-daisy": ("daisy.dsk", lambda p: amx_disk(p, True)),
        "falcon-dsp": ("dsp.st", dsp_floppy), "st-keys": ("keys.st", st_floppy), "pcw-keys": ("keys.dsk", pcw_disk)}


def read_conf():
    conf = {}
    try:
        with open(os.path.join(DATA, "smoke.conf")) as f:
            for line in f:
                if "=" in line and not line.lstrip().startswith("#"):
                    key, value = line.split("=", 1)
                    conf[key.strip()] = value.strip()
    except OSError:
        pass
    return conf


class Console:
    def __init__(self, port, seconds=15):
        end = time.time() + seconds
        while True:
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                if time.time() > end:
                    raise
                time.sleep(0.2)
        self.buf = b""

    def line(self, seconds):
        end = time.time() + seconds
        while b"\n" not in self.buf:
            self.sock.settimeout(max(0.01, end - time.time()))
            try:
                data = self.sock.recv(4096)
            except socket.timeout:
                return None
            if not data:
                return None
            self.buf += data
        line, self.buf = self.buf.split(b"\n", 1)
        return line.decode(errors="replace")

    def command(self, cmd, until=None, seconds=5):
        """Send cmd; its answer's lines till one starting with one of until (else the first)"""
        self.sock.sendall(cmd.encode() + b"\n")
        lines = []
        while True:
            line = self.line(seconds)
            if line is None:
                return lines
            lines.append(line)
            if until is None or line.startswith(until):
                return lines


def run_test(t, conf, record, builds, out):
    name, project = t["name"], t["project"]
    program = os.path.join(builds, project, project) if builds else os.path.join(DEV, project, "build", project)
    if os.name == "nt":
        # win_build.ps1 uses the Visual Studio multi-config layout.
        root = os.path.dirname(program)
        program = next((os.path.join(root, sub, project + ".exe")
                        for sub in ("Release", "", "RelWithDebInfo", "Debug")
                        if os.path.isfile(os.path.join(root, sub, project + ".exe"))), program + ".exe")
    if not os.path.exists(program):
        return "skipped", f"no {program}"
    missing = [i for i in t.get("images", []) if i not in MADE and i not in conf]
    if missing:
        return "skipped", f"no {', '.join(missing)} in smoke.conf"
    data = os.path.join(BASE, "data")
    config = os.path.join(BASE, "config")
    for d in (data, config):
        shutil.rmtree(d, ignore_errors=True)
    folder = os.path.join(data, t["folder"])
    # Installed guest disks may contain registration details.
    os.makedirs(folder, mode=0o700)
    os.makedirs(config)
    os.makedirs(out, exist_ok=True)
    roms = os.path.join(DATA, t["folder"], "roms")
    if t.get("rom") and not os.path.isfile(os.path.join(roms, t["rom"])):
        return "skipped", f"no {t['rom']} in {roms}"
    if os.path.isdir(roms):
        shutil.copytree(roms, os.path.join(folder, "roms"))
    images = []
    for key in t.get("images", []):
        if key in MADE:
            images.append(os.path.join(folder, MADE[key][0]))
            MADE[key][1](images[-1])
        else:
            images.append(os.path.join(folder, conf[key]))
            shutil.copyfile(os.path.join(DATA, t["folder"], conf[key]), images[-1])
    for key in t.get("files", []):
        MADE[key][1](os.path.join(folder, MADE[key][0]))
    # A test name can prefix another (pc, pc-win95, pc-win95-dos).
    for old in os.listdir(out):
        prefix, _, suffix = old.rpartition("-")
        if prefix == name and (suffix == "diff.png" or (suffix.endswith(".png") and suffix[:-4].isdigit())):
            os.remove(os.path.join(out, old))
    log = open(os.path.join(out, name + "-log.txt"), "w")
    args = [program, "--start", "--no-sound", "--no-stdin", "-p", str(PORT), "-w", "0", "--data", data]
    for c in t.get("choices", []):
        args += ["--choice", c]
    env = dict(os.environ, XDG_CONFIG_HOME=config, SDL_VIDEO_DRIVER="offscreen")
    if os.name == "nt":
        env["APPDATA"] = config  # sdlemu uses APPDATA instead of XDG_CONFIG_HOME
    proc = subprocess.Popen(args + images, cwd=os.path.dirname(program), env=env, stdin=subprocess.DEVNULL,
                            stdout=log, stderr=subprocess.STDOUT)
    try:
        con = Console(PORT)
        info = con.command("i")
        if not info or ": running" not in info[0]:
            return "failed", "didn't start: " + " / ".join(info)
        for step in t["steps"]:
            if step.startswith("@"):
                time.sleep(float(step[1:]))
            elif step == "u" or step.startswith("u "):
                answer = con.command(step, until=("typed", "still typing", "no typing"), seconds=70)
                if not answer or not answer[-1].startswith("typed"):
                    return "failed", f"{step}: {answer[-1] if answer else 'no answer'}"
            elif step.startswith(("pad ", "M ")):
                answer = con.command(step, until=("ok", "? "))
                if not answer or answer[-1] != "ok":
                    return "failed", f"{step}: {answer[-1] if answer else 'no answer'}"
            else:
                con.command(step)
        shots = []
        for k in range(SHOTS):
            path = os.path.join(out, f"{name}-{k}.png")
            answer = con.command("s " + path, until=("screenshot", "no screenshot"))
            if not answer or not answer[-1].startswith("screenshot "):
                return "failed", "no picture"
            shots.append(path)
            time.sleep(SHOT_GAP)
        con.command("q", seconds=2)
    except OSError as e:
        return "failed", f"console: {e}"
    finally:
        try:
            proc.wait(5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        log.close()
    crop = t.get("crop")

    def picture(path):
        a = np.asarray(Image.open(path).convert("RGB"))
        if crop:
            x, y, w, h = crop
            a = a[y:y + h, x:x + w]
        return a

    pictures = [picture(p) for p in shots]
    ref_path = os.path.join(REFS, name + ".png")
    if record:
        os.makedirs(REFS, exist_ok=True)
        Image.fromarray(pictures[0]).save(ref_path)
        return "recorded", os.path.relpath(ref_path, DEV)
    if not os.path.exists(ref_path):
        return "failed", "no reference (--record makes one)"
    ref = np.asarray(Image.open(ref_path).convert("RGB"))
    if pictures[0].shape != ref.shape:
        return "failed", f"{pictures[0].shape[1]} x {pictures[0].shape[0]}, the reference " \
                         f"{ref.shape[1]} x {ref.shape[0]}"
    same = np.zeros(ref.shape[:2], bool)
    for p in pictures:
        same |= (p == ref).all(axis=2)
    bad = int((~same).sum())
    if bad:
        diff = pictures[0].copy()
        diff[~same] = (255, 0, 0)
        Image.fromarray(diff).save(os.path.join(out, name + "-diff.png"))
        return "failed", f"{bad} pixels differ ({os.path.join(out, name + '-diff.png')})"
    return "ok", ""


def option(args, name):
    """The value after `name` in args (both taken out of them), or None"""
    if name not in args:
        return None
    i = args.index(name)
    if i + 1 == len(args):
        sys.exit(f"{name} wants a folder")
    value = args[i + 1]
    del args[i:i + 2]
    return os.path.abspath(value)


def lock():
    """One smoke test at a time: they share BASE and the console's port"""
    os.makedirs(BASE, exist_ok=True)
    fd = os.open(BASE + ".lock", os.O_RDWR | os.O_CREAT, 0o644)
    if os.name == "nt":
        import errno
        import msvcrt
        while True:
            try:
                msvcrt.locking(fd, msvcrt.LK_NBLCK, 1)
                return fd
            except OSError as exc:
                if exc.errno not in (errno.EACCES, errno.EAGAIN, errno.EDEADLK):
                    raise
                time.sleep(0.5)
    import fcntl
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print("another smoke test is running: waiting for it", flush=True)
        fcntl.flock(fd, fcntl.LOCK_EX)
    return fd


def main():
    args = sys.argv[1:]
    if "--help" in args or "-h" in args:
        print(__doc__)
        return 0
    builds = option(args, "--builds")
    out = option(args, "--out") or os.path.join(BASE, "out")
    record = "--record" in args
    if "--list" in args:
        for t in TESTS:
            needs = "; ".join(f"{k}: {v}" for k, v in t.get("needs", {}).items())
            print(f"{t['name']:9} {t['project']:12} {needs}")
        return 0
    others = [a for a in args if a.startswith("-") and a not in ("--record", "--list")]
    if others:
        sys.exit(f"no option {others[0]} (--help)")
    names = [a.removeprefix("sdl") for a in args if not a.startswith("--")]
    unknown = [n for n in names if n not in [t["name"] for t in TESTS] + ["ste"]]
    if unknown:
        sys.exit(f"no test for {', '.join(unknown)} (--list)")
    names = ["st" if n == "ste" else n for n in names]
    conf = read_conf()
    lock()  # (held till the program ends: the descriptor is never closed)
    failed = 0
    for t in TESTS:
        if names and t["name"] not in names:
            continue
        start = time.time()
        result, detail = run_test(t, conf, record, builds, out)
        failed += result == "failed"
        print(f"{t['name']:9} {result:9} {time.time() - start:5.1f} s  {detail}", flush=True)
    return failed


if __name__ == "__main__":
    sys.exit(main())
