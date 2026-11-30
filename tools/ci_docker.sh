#!/bin/bash
# ci_docker.sh [--out DIR] [ci_build.sh's options and machines]: the
# workflow's Linux x86-64 job on this computer, in Docker: Ubuntu 24.04 with
# the workflow's packages and its SDL built from source (both read from
# .github/workflows/build.yml; no SDL3_ttf), then tools/ci_build.sh on the
# repos beside sdlemu, as they are here (uncommitted changes too; mounted
# read-only, so no --clone). Its logs and setup screens to DIR (default
# ${TMPDIR:-/tmp}/sdlemu-ci-docker).
#   CC=clang ci_docker.sh ...   clang instead of GCC (the image has both)
# The image (sdlemu-ci:<SDL version>-<the packages' checksum>) is made the
# first time (~3 minutes), then reused: a change to either makes a new one.
# A workflow change tried here before a push. (Snap's Docker sees neither
# /tmp nor hidden folders: the Dockerfile goes in on stdin, the results
# come out as a tar on stdout.)
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
root=$(dirname "$here")
out=${TMPDIR:-/tmp}/sdlemu-ci-docker
args=()
while [ $# -gt 0 ]; do
    case $1 in
    --out) out=$2; shift ;;
    -h | --help) sed -n '2,14p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) args+=("$1") ;;
    esac
    shift
done
command -v docker > /dev/null || { echo "ci_docker.sh: no docker" >&2; exit 1; }

yml=$here/.github/workflows/build.yml
sdl=$(sed -n 's/^ *SDL_VERSION: *//p' "$yml")
# the Linux Packages step's list: the first apt-get install command (not a
# comment), its continued lines too
pkgs=$(awk '/^[[:space:]]*(sudo )?apt-get install/ { f = 1 } f { print } f && !/\\$/ { exit }' "$yml" |
    sed 's/.*apt-get install -y -q//; s/\\$//' | tr -s ' \n' ' ')
[ -n "$sdl" ] && [ -n "$pkgs" ] || { echo "ci_docker.sh: no SDL version or packages in $yml" >&2; exit 1; }
image=sdlemu-ci:$sdl-$(echo "$pkgs" | cksum | cut -d' ' -f1)

if ! docker image inspect "$image" > /dev/null 2>&1; then
    echo "ci_docker.sh: making $image (SDL $sdl;$pkgs)" >&2
    docker build -q -t "$image" - >&2 <<EOF || exit 1
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update -q && apt-get install -y -q ca-certificates build-essential clang cmake git pkg-config $pkgs \
    && rm -rf /var/lib/apt/lists/*
RUN git -c advice.detachedHead=false clone -q --depth 1 --branch release-$sdl https://github.com/libsdl-org/SDL /tmp/sdl \
    && cmake -S /tmp/sdl -B /tmp/sdl-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/opt/sdl3 \
        -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF > /dev/null \
    && cmake --build /tmp/sdl-build > /dev/null && cmake --install /tmp/sdl-build > /dev/null \
    && rm -rf /tmp/sdl /tmp/sdl-build
ENV PKG_CONFIG_PATH=/opt/sdl3/lib/pkgconfig LD_LIBRARY_PATH=/opt/sdl3/lib
RUN git config --global --add safe.directory '*'
EOF
fi

mkdir -p "$out"
rm -f "$out"/*.log "$out"/setup-*.png
# ci_build.sh's own output to stderr (the terminal), its files as a tar on stdout
docker run --rm -i -e CC -v "$root:$root:ro" "$image" bash -c '
    "$0"/tools/ci_build.sh --out /out "$@" >&2
    rc=$?
    mkdir -p /out && cd /out && shopt -s nullglob && tar -cf - -T /dev/null *.log setup-*.png
    exit $rc' "$here" ${args[@]+"${args[@]}"} | tar -C "$out" -xf -
rc=${PIPESTATUS[0]}
echo "ci_docker.sh: logs and setup screens in $out" >&2
exit "$rc"
