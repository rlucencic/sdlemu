#!/bin/bash
# tools/console.sh [-p port] 'cmd' ['@secs' | 'cmd' ...]
#
# Line commands to an sdl* emulator's console on the Pi (127.0.0.1:6400 there,
# through ssh; RPI5_HOST, default robert-pi5): '@n' waits n seconds between
# them, 'u' till the machine has typed what T gave it (the commands after it
# go once its answer has come); the answers come back at the end. E.g.
#   tools/console.sh 'T 10 PRINT "HI"\n' @4 'T RUN\n' @2 's /tmp/a.png' i
#   tools/console.sh 'T 10 PRINT "HI"\n' 'T RUN\n' u @1 's /tmp/a.png'
port=6400
if [ "$1" = "-p" ]; then port=$2; shift 2; fi
script="exec 3<>/dev/tcp/127.0.0.1/$port || exit 1; "
for c in "$@"; do
    if [[ "$c" == @* ]]; then
        script+="sleep ${c#@}; "
    elif [[ "$c" == u || "$c" == "u "* ]]; then
        limit=${c#u}; limit=${limit// /}; limit=${limit:-60}
        script+="printf '%s\n' $(printf '%q' "$c") >&3; "
        script+="while IFS= read -r -t $(( ${limit%.*} + 5 )) l <&3; do printf '%s\n' \"\$l\"; "
        script+="case \"\$l\" in typed|'no typing'|'still typing'*|'? u'*) break;; esac; done; "
    else
        script+="printf '%s\n' $(printf '%q' "$c") >&3; "
    fi
done
script+="timeout 1 cat <&3; true"
ssh -o BatchMode=yes "${RPI5_HOST:-robert-pi5}" "$script"
