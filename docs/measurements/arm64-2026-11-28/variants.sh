#!/bin/bash
# The compiler variants on one machine per CPU core: builds, PGO training, then
# warp throughput for the default build again and each variant
cd /tmp/prof
declare -A PROJ=([zx]=sdlzx [c64]=sdlcbm [coco]=sdlcoco [gs]=sdlgs [pc]=sdlpc [st]=sdlste [mac3]=sdlmac3 [arc]=sdlarc [a1200]=sdlami)
MACH="zx c64 coco gs pc st mac3 arc a1200"
projects=$(for m in $MACH; do echo ${PROJ[$m]}; done)
for v in a76 o3 lto clang pgo-gen; do bash vbuild.sh $v $projects || exit 1; done
for m in $MACH; do REAL=0 BUILDS=/tmp/bvar/pgo bash measure.sh train $m > /dev/null; done
ls /tmp/pgo/*/ | head -3
bash vbuild.sh pgo $projects || exit 1
export REAL=0
bash measure.sh base2 $MACH
for v in a76 o3 lto clang pgo; do BUILDS=/tmp/bvar/$v bash measure.sh $v $MACH; done
echo done
