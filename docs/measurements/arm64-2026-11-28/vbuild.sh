#!/bin/bash
# vbuild.sh <variant> <project ...>: the projects built with a compiler
# variant into /tmp/bvar/<variant>/<project> (the sources as they are)
#   a76      gcc -O2 -mcpu=cortex-a76 (the default build is -O2, no -mcpu)
#   o3       gcc -O3 -mcpu=cortex-a76
#   lto      gcc -O2 -mcpu=cortex-a76, link-time optimization
#   pgo-gen  gcc -O2 -mcpu=cortex-a76 instrumented: a training run writes
#            /tmp/pgo/<project>; then
#   pgo      the same folder rebuilt with that profile
#   clang    clang -O2 -mcpu=cortex-a76 (Apple's compiler family)
set -e
V=$1
shift
for p in "$@"; do
    cc=gcc type=RelWithDebInfo lto=OFF flags="-mcpu=cortex-a76" dir=/tmp/bvar/$V/$p
    case $V in
    o3) type=Release ;;
    lto) lto=ON ;;
    pgo-gen) dir=/tmp/bvar/pgo/$p; flags="$flags -fprofile-generate=/tmp/pgo/$p -fprofile-update=atomic" ;;
    pgo) flags="$flags -fprofile-use=/tmp/pgo/$p -fprofile-partial-training -Wno-missing-profile" ;;
    clang) cc=clang ;;
    esac
    cmake -S ~/Development/$p -B $dir -G Ninja -DCMAKE_C_COMPILER=$cc -DCMAKE_BUILD_TYPE=$type \
        -DCMAKE_C_FLAGS="$flags" -DCMAKE_C_FLAGS_RELWITHDEBINFO="-O2 -DNDEBUG" \
        -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=$lto > /dev/null
    start=$(date +%s)
    cmake --build $dir > $dir.log 2>&1 || { echo "$V $p: build failed"; tail -5 $dir.log; exit 1; }
    echo "$V $p: built in $(( $(date +%s) - start )) s, $(stat -c %s $dir/$p) bytes"
done
