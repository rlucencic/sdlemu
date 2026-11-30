#!/usr/bin/env python3
"""tools/smoke.py [--record] [--list] [--builds DIR] [--out DIR] [machine ...]: a smoke test of the sdl* machines (on the Pi)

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
it. The ST's floppy is made here (an AUTO program that echoes the keys).

  --record      the first picture of each test as its new reference: look at it
  --list        the tests and what they need
  --builds DIR  the programs from DIR/sdl<machine>/sdl<machine> (ci_build.sh's
                --out), not the projects' build folders
  --out DIR     the logs and pictures there

Exit status: the number of tests that failed. Every test's log and pictures,
and a failed one's differences in red: /tmp/sdlemu-smoke/out (or --out). One
smoke test at a time (they share the folder and the port): a second waits.
"""
import fcntl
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
BASE = "/tmp/sdlemu-smoke"
PORT = 6419
SHOTS, SHOT_GAP = 6, 0.15

UPPER = ['T 10 PRINT "ONE"\\n', 'T 20 PRINT "TWO"\\n', "T LIST\\n", "T RUN\\n"]
LOWER = ['T 10 print "one"\\n', 'T 20 print "two"\\n', "T list\\n", "T run\\n"]
BASIC = ["u", "@1"]


def joystick_basic(reading, held, start=True):
    """UPPER with a line 30 printing the joystick (`reading`), run with the
    console's pad 0 holding `held` (its Start RUN's Return; start=False:
    typed, the XL's Start being its START key). Machines whose joystick has
    lines of its own, not the keyboard's (the C64's and CPC's would type
    while it's held)
    """
    run = ["T RUN", "u", f"pad 0 {held} start", "@0.15", f"pad 0 {held}"] if start else ["T RUN\\n"]
    return UPPER[:2] + [f"T 30 PRINT {reading}\\n", "T LIST\\n", f"pad 0 {held}"] + run + BASIC


# UPPER with RUN's Return the console's pad's B (a machine without
# joysticks: the pad's keys)
PAD_KEYS_RUN = UPPER[:3] + ["T RUN", "u", "pad 0 b", "@0.15", "pad 0"] + BASIC

# Each test: the project, its data folder, setup choices (--choice), disk
# images (smoke.conf's keys; "st-keys" the floppy made here), console steps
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
    dict(name="ql", project="sdlql", folder="ql",
         steps=["warp on", "@16", "warp off", "k 57", "@3"] + UPPER + ["u", "@2"]),
    dict(name="electron", project="sdlelectron", folder="electron", steps=["@4"] + PAD_KEYS_RUN),
    dict(name="oric", project="sdloric", folder="oric", steps=["@4"] + UPPER + BASIC),
    # The ROM's start-up screen takes the first key to leave it, and ignores
    # keys too soon after the reset (8 s at real speed wasn't always enough:
    # line 10's "1" went instead)
    dict(name="coupe", project="sdlcoupe", folder="coupe",
         steps=["warp on", "@12", "warp off", "@1", "k 2c", "@1"] + LOWER + BASIC),
]

# The ST's AUTO program: prints "keys:", then echoes every key (Cconin), a
# line feed after Return
KEYS_PRG = struct.pack(">HIIIIIIH", 0x601A, 0x30, 0, 0, 0, 0, 0, 0) + bytes.fromhex(
    "487A0026" "3F3C0009" "4E41" "5C8F"         # Cconws("keys:\r\n")
    "3F3C0001" "4E41" "548F"                    # loop: Cconin()
    "0C00000D" "66F2"                           # not Return: loop
    "3F3C000A" "3F3C0002" "4E41" "588F" "60E4"  # Cconout('\n'), loop
) + b"keys:\r\n\0" + b"\0\0\0\0"


def st_floppy(path):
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
    entry(14 * 512 + 64, b"KEYS    PRG", 0x20, 3, len(KEYS_PRG))
    img[16 * 512:16 * 512 + len(KEYS_PRG)] = KEYS_PRG   # cluster 3
    with open(path, "wb") as f:
        f.write(img)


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
    if not os.path.exists(program):
        return "skipped", f"no {program}"
    missing = [i for i in t.get("images", []) if i != "st-keys" and i not in conf]
    if missing:
        return "skipped", f"no {', '.join(missing)} in smoke.conf"
    data = os.path.join(BASE, "data")
    config = os.path.join(BASE, "config")
    for d in (data, config):
        shutil.rmtree(d, ignore_errors=True)
    folder = os.path.join(data, t["folder"])
    os.makedirs(folder)
    os.makedirs(config)
    os.makedirs(out, exist_ok=True)
    roms = os.path.join(DATA, t["folder"], "roms")
    if os.path.isdir(roms):
        shutil.copytree(roms, os.path.join(folder, "roms"))
    images = []
    for key in t.get("images", []):
        if key == "st-keys":
            images.append(os.path.join(folder, "keys.st"))
            st_floppy(images[-1])
        else:
            images.append(os.path.join(folder, conf[key]))
            shutil.copyfile(os.path.join(DATA, t["folder"], conf[key]), images[-1])
    for old in os.listdir(out):
        if old.startswith(name + "-"):
            os.remove(os.path.join(out, old))
    log = open(os.path.join(out, name + "-log.txt"), "w")
    args = [program, "--start", "--no-sound", "--no-stdin", "-p", str(PORT), "-w", "0", "--data", data]
    for c in t.get("choices", []):
        args += ["--choice", c]
    env = dict(os.environ, XDG_CONFIG_HOME=config, SDL_VIDEO_DRIVER="offscreen")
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
            elif step.startswith("pad "):
                answer = con.command(step)
                if answer != ["ok"]:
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
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print("another smoke test is running: waiting for it", flush=True)
        fcntl.flock(fd, fcntl.LOCK_EX)
    return fd


def main():
    args = sys.argv[1:]
    builds = option(args, "--builds")
    out = option(args, "--out") or os.path.join(BASE, "out")
    record = "--record" in args
    if "--list" in args:
        for t in TESTS:
            needs = "; ".join(f"{k}: {v}" for k, v in t.get("needs", {}).items())
            print(f"{t['name']:9} {t['project']:12} {needs}")
        return 0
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
