#!/bin/bash
# ci_build.sh [--clone] [--run] [--out DIR] [machine ...]: every sdl* machine
# (or those named: zx cpc cbm ...) configured afresh and built from the repos
# beside sdlemu, each in DIR/sdl<machine> (default ${TMPDIR:-/tmp}/sdlemu-ci:
# the projects' own build/ folders untouched).
#   --clone  clones the repos missing beside sdlemu (esp32emu, the esp32
#            siblings and the sdl projects from github.com/rlucencic, shallow)
#   --run    starts each machine built headless (offscreen, no sound, no
#            ROMs, a scratch HOME) and takes its setup screen through the
#            console (DIR/setup-<machine>.png); it must draw it and quit
# Then a table: built (its warnings, "warning:" lines), ran. With
# $GITHUB_STEP_SUMMARY set, the table, the commits built and what failed in
# Markdown there too. Exit 1 if a build or a run failed.
# .github/workflows/build.yml runs it on Linux x86-64 and macOS arm64.
# (bash 3.2 and no GNU tools: macOS's)
set -u
MACHINES="zx cpc cbm coco gs msx xl ste pc mac mac2 mac3 arc ami ql electron oric coupe pcw sun sgi"
here=$(cd "$(dirname "$0")/.." && pwd)
root=$(dirname "$here")
# sdltt (the TT and Falcon, esp32ste's core) where it's beside sdlemu: its
# repo is private, so not on GitHub's runners or in the nightly's clones
[ -d "$root/sdltt" ] && MACHINES="$MACHINES tt"
out=${TMPDIR:-/tmp}/sdlemu-ci
clone=0 run=0 list=""
while [ $# -gt 0 ]; do
    case $1 in
    --clone) clone=1 ;;
    --run) run=1 ;;
    --out) out=$2; shift ;;
    -h | --help) sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    -*) echo "ci_build.sh: no option $1 (--help)" >&2; exit 2 ;;
    *)
        case " $MACHINES " in
        *" $1 "*) list="$list $1" ;;
        *) echo "ci_build.sh: no machine $1 ($MACHINES)" >&2; exit 2 ;;
        esac ;;
    esac
    shift
done
[ -n "$list" ] || list=$MACHINES
mkdir -p "$out"
out=$(cd "$out" && pwd)
summary=${GITHUB_STEP_SUMMARY:-/dev/null}

repos="sdlemu esp32emu"
for m in $list; do
    case $m in
    tt) sibling=esp32ste ;;             # (the TT and the Falcon are esp32ste's core, ST_TT)
    *) sibling=esp32$m ;;
    esac
    case " $repos " in *" $sibling "*) ;; *) repos="$repos $sibling" ;; esac
    repos="$repos sdl$m"
done
for r in $repos; do
    [ -d "$root/$r" ] && continue
    if [ $clone = 0 ]; then
        echo "ci_build.sh: no $root/$r (--clone clones it)" >&2; exit 1
    fi
    git clone -q --depth 1 "https://github.com/rlucencic/$r" "$root/$r" || { echo "ci_build.sh: can't clone $r" >&2; exit 1; }
done
echo "Built from:"
{ echo "<details><summary>Built from</summary>"; echo; } >> "$summary"
for r in $repos; do
    c=$(git -C "$root/$r" log -1 --format='%h %cs %s' 2>/dev/null || echo "(not a git checkout)")
    printf '  %-14s %s\n' "$r" "$c"
    echo "- \`$r\` $c" >> "$summary"
done
{ echo; echo "</details>"; echo; } >> "$summary"
echo "$(cmake --version | head -1); $(${CC:-cc} --version 2>&1 | head -1); SDL $(pkg-config --modversion sdl3 2>/dev/null || echo "not found"), SDL3_ttf $(pkg-config --modversion sdl3-ttf 2>/dev/null || echo "none")" |
    tee -a "$summary"
echo >> "$summary"

# run_machine <machine>: its setup screen drawn through the console, then q
run_machine() {
    local m=$1 home=$out/home-$1 png=$out/setup-$1.png log=$out/run-$1.log pid t=0 rc
    rm -rf "$home" "$png"
    mkdir -p "$home/data"
    printf 'window %s\nq\n' "$png" |
        HOME="$home" XDG_CONFIG_HOME="$home/.config" SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy \
            "$out/sdl$m/sdl$m" --no-sound -p 0 -w 0 -d "$home/data" > "$log" 2>&1 &
    pid=$!
    while kill -0 $pid 2> /dev/null && [ $t -lt 60 ]; do
        sleep 1
        t=$((t + 1))
    done
    if kill -0 $pid 2> /dev/null; then
        kill -9 $pid 2> /dev/null
        wait $pid 2> /dev/null
        echo "(still running after 60 s: killed)" >> "$log"
        return 1
    fi
    wait $pid
    rc=$?
    [ $rc = 0 ] || echo "(exit status $rc)" >> "$log"
    [ $rc = 0 ] && [ -s "$png" ] && grep -q '^window ' "$log" && grep -q '^bye' "$log"
}

failed=""
printf '\n%-9s %-7s %8s %-7s %6s\n' machine build warnings run s
{ echo "| machine | build | warnings | run | s |"; echo "|---|---|---:|---|---:|"; } >> "$summary"
for m in $list; do
    t0=$(date +%s)
    log=$out/build-$m.log
    rm -rf "$out/sdl$m"
    if cmake -S "$root/sdl$m" -B "$out/sdl$m" -G Ninja > "$log" 2>&1 && cmake --build "$out/sdl$m" >> "$log" 2>&1; then
        built=ok
    else
        built=FAILED
        failed="$failed build-$m"
    fi
    warnings=$(grep -c 'warning:' "$log")
    ran=-
    if [ $run = 1 ] && [ $built = ok ]; then
        if run_machine "$m"; then ran=ok; else ran=FAILED; failed="$failed run-$m"; fi
    fi
    s=$(($(date +%s) - t0))
    printf '%-9s %-7s %8s %-7s %6s\n' "$m" $built "$warnings" $ran $s
    echo "| $m | $built | $warnings | $ran | $s |" >> "$summary"
done

for m in $list; do
    log=$out/build-$m.log
    if grep -q 'warning:' "$log"; then
        { echo; echo "<details><summary>sdl$m's warnings</summary>"; echo; echo '```'
          grep 'warning:' "$log" | sed "s|$root/||" | sort -u | head -40; echo '```'; echo "</details>"; } >> "$summary"
    fi
done
for f in $failed; do
    log=$out/$f.log
    echo
    echo "== $f: the end of $log"
    tail -25 "$log"
    { echo; echo "<details open><summary>$f</summary>"; echo; echo '```'; tail -25 "$log" | sed "s|$root/||"; echo '```'
      echo "</details>"; } >> "$summary"
done
[ -z "$failed" ]
