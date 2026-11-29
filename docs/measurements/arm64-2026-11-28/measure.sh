#!/bin/bash
# measure.sh <label> [machine ...]
#
# Each machine on a workload, headless, in a scratch data folder and settings
# file: 8 s at real speed (the emulation and window threads' load), then 8 s
# in warp (its speed: how many times real time it runs) with the sampler on.
# BUILDS=<dir> takes the programs from <dir>/<project>/<project> instead of
# ~/Development/<project>/build/<project> (compiler-flag variants).
set -u
export LC_NUMERIC=C
LABEL=$1
shift
T=/tmp/sdlemu-perf
P=/tmp/prof
export SDLEMU_HOME=$T/data XDG_CONFIG_HOME=$T/config
CP=6401
WP=8081
mkdir -p $P

setup() {
    [ -d $T/data ] && return
    mkdir -p $T/data $T/config
    for d in ~/sdlemu/*/roms; do
        m=$(basename "$(dirname "$d")")
        mkdir -p $T/data/$m
        cp -r "$d" $T/data/$m/
    done
    cp ~/sdlemu/apple2gs/Tour20.po $T/data/apple2gs/
    cp ~/sdlemu/mac/SYSTEM_755_50MB.dsk $T/data/mac/sys.dsk
    cp ~/sdlemu/pc/BENCH.img $T/data/pc/
    cp ~/sdlemu/xl/DEMOS1.XFD $T/data/xl/
    cp ~/sdlemu/st/GEMBENCH.ST $T/data/st/
    cp ~/sdlemu/arc/RO3Apps1.adf $T/data/arc/
    cp ~/sdlemu/amiga/AerialRacers.rp9 ~/sdlemu/amiga/ChristmasBreakdown.rp9 $T/data/amiga/
    cp ~/sdlemu/amiga/"Kick Off 2 (Dino Dini, 1990, Amiga).rp9" $T/data/amiga/ko2.rp9
}

cmd() {
    exec 3<>/dev/tcp/127.0.0.1/$CP || return 1
    for c in "$@"; do printf '%s\n' "$c" >&3; done
    timeout 1 cat <&3 > /dev/null
    exec 3<&-
}

status() {  # n samples a second apart: the averages of speed, load[0], load[1]
    for i in $(seq $1); do curl -s localhost:$WP/api/status; echo; sleep 1; done | python3 $P/status.py
}

run() {     # name project boot-seconds typed-text [options and images]
    local name=$1 p=$2 boot=$3 text=$4
    shift 4
    local exe=~/Development/$p/build/$p
    [ -n "${BUILDS:-}" ] && exe=$BUILDS/$p/$p
    (cd ~/Development/$p && SDL_VIDEO_DRIVER=offscreen LD_PRELOAD=$P/sampler.so SAMPLE_OUT=$P/$LABEL-$name.txt \
        exec $exe --no-stdin -S -p $CP -w $WP "$@") > $P/$LABEL-$name.log 2>&1 < /dev/null &
    local pid=$!
    for i in $(seq 50); do (exec 3<>/dev/tcp/127.0.0.1/$CP) 2> /dev/null && break; sleep 0.2; done
    sleep $boot
    if [ -n "$text" ]; then
        cmd "T $text"
        sleep 8
    fi
    speed=- load0=- load1=-
    [ "${REAL:-1}" = 1 ] && read speed load0 load1 < <(status 8)
    cmd "warp on"
    sleep 2
    kill -USR1 $pid
    read wspeed wload0 wload1 < <(status 8)
    kill -USR2 $pid
    sleep 1
    cmd "warp off" "s $P/$LABEL-$name.png"
    sleep 0.5
    cmd q
    for i in $(seq 50); do kill -0 $pid 2> /dev/null || break; sleep 0.2; done
    kill $pid 2> /dev/null
    printf "%-12s real %4s%%: emulation %5s%% of a core, window %5s%% | warp %6s%% (%5.1fx real time), window %5s%%\n" \
        $name $speed $load1 $load0 $wspeed "$(echo "$wspeed / 100" | bc -l)" $wload0
}

setup
LOOP='10 FOR I=1 TO 1E9:NEXT I\nRUN\n'
for m in ${@:-zx cpc c64 coco gs msx xl st pc mac mac2 mac3 arc a500 a1200}; do
    case $m in
    zx)    run zx sdlzx 4 "$LOOP" ;;
    cpc)   run cpc sdlcpc 4 "$LOOP" ;;
    c64)   run c64 sdlcbm 4 "$LOOP" ;;
    coco)  run coco sdlcoco 4 "$LOOP" ;;
    gs)    run gs sdlgs 40 "" $T/data/apple2gs/Tour20.po ;;
    msx)   run msx sdlmsx 8 "$LOOP" ;;
    xl)    run xl sdlxl 6 "$LOOP" ;;
    st)    run st sdlste 25 "" $T/data/st/GEMBENCH.ST ;;
    pc)    run pc sdlpc 30 "" $T/data/pc/BENCH.img ;;
    mac)   run mac sdlmac 50 "" --choice "Model=Mac Plus" $T/data/mac/sys.dsk ;;
    mac2)  run mac2 sdlmac2 50 "" --choice "Model=Mac LC" $T/data/mac/sys.dsk ;;
    mac3)  run mac3 sdlmac3 50 "" --choice "Model=LC III" --choice "Memory=8 MB" $T/data/mac/sys.dsk ;;
    arc)   run arc sdlarc 30 "" ;;
    a500)  run a500 sdlami 30 "" --choice Model=A500 --choice Kickstart=1.3 $T/data/amiga/ko2.rp9 ;;
    a1200r) run a1200r sdlami 45 "" --choice Model=A1200 --choice Kickstart=3.1 $T/data/amiga/AerialRacers.rp9 ;;
    a1200) run a1200 sdlami 40 "" --choice Model=A1200 --choice Kickstart=3.1 $T/data/amiga/ChristmasBreakdown.rp9 ;;
    esac
done
