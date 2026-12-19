#!/bin/bash
# nightly.sh [--install | --status | --run]: the smoke test every night on the
# repos' main (on the Pi, from cron). GitHub's build check builds and starts
# the machines but can't run them: the smoke test needs the ROMs and disk
# images, which stay here. And the esp32 siblings' cores change without a
# push to sdlemu.
#
# Shallow clones of every repo of its own in $SDLEMU_NIGHTLY (default
# ~/sdlemu-nightly; never the trees pi.sh syncs into), each brought to
# GitHub's main; every machine configured afresh, built and started
# (ci_build.sh --run); then smoke.py on those builds, the data folder's ROMs
# and smoke.conf's images (~/sdlemu, or $SDLEMU_HOME). ~15 minutes on the Pi.
#   (none)     the clones' sdlemu brought to main, then its nightly.sh --run
#   --run [machine ...]  the night's run (the clones' own nightly.sh only;
#              machines named: those alone built and tested, to try it)
#   --install  the cron line (02:30 every night), the clones' sdlemu made first
#   --status   the last night's report and the last two weeks' lines
# In $SDLEMU_NIGHTLY: last.txt (the report: what changed since the night
# before, the build check's output, the smoke test's), history.txt (a line a
# night), runs/<date>/ (the commits, ci_build's logs and setup screens, the
# smoke test's logs and pictures; the last 14 nights), builds/ (the last
# night's builds). Exit 1 when anything failed.
# A failed night opens a GitHub issue (label nightly; later failures comment
# on it, the next night that passes closes it): the Pi's gh logged in.
# SDLEMU_NIGHTLY_ISSUE=dry writes the issue (runs/<date>/issue.md) but sends
# nothing, =no not even that.
set -u
export PATH=/usr/local/bin:/usr/bin:/bin:$PATH
N=${SDLEMU_NIGHTLY:-$HOME/sdlemu-nightly}
KEEP=14

# sync <repo>: $N/<repo>, a shallow clone of github.com/rlucencic/<repo>, at
# origin/main and nothing else in it
sync() {
    local d=$N/$1
    if [ -d "$d/.git" ]; then
        git -C "$d" fetch -q --depth 1 origin main && git -C "$d" reset -q --hard FETCH_HEAD && git -C "$d" clean -qfdx
    else
        rm -rf "$d" && git clone -q --depth 1 "https://github.com/rlucencic/$1" "$d"
    fi
}

# private: stdin with the home folder as ~ and smoke.conf's disk image names
# as <image> (for GitHub: the repo is public)
private() {
    python3 -c '
import sys
home, conf = sys.argv[1], sys.argv[2]
names = []
try:
    for line in open(conf):
        value = line.split("#", 1)[0].partition("=")[2].strip()
        if value:
            names.append(value)
except OSError:
    pass
text = sys.stdin.read().replace(home, "~")
for name in sorted(names, key=len, reverse=True):
    text = text.replace(name, "<image>")
sys.stdout.write(text)' "$HOME" "${SDLEMU_HOME:-$HOME/sdlemu}/smoke.conf"
}

# issue: GitHub's issue (.github/workflows/nightly-report.yml, run as
# github-actions[bot]: GitHub tells an account nothing of its own doings)
# when the night failed, or passed while the last failure's issue is open
issue() {
    local repo open md=$run/issue.md how=${SDLEMU_NIGHTLY_ISSUE:-yes}
    [ "$how" = no ] && return 0
    command -v gh > /dev/null && gh auth status > /dev/null 2>&1 || { echo "nightly.sh: no gh logged in: no issue"; return 0; }
    repo=$(git -C "$here" remote get-url origin | sed -E 's#^(https://github\.com/|git@github\.com:)##; s#\.git$##')
    open=$(gh issue list -R "$repo" --label nightly --state open --json number --jq '.[0].number // empty' 2> /dev/null)
    [ "$verdict" = FAILED ] || [ -n "$open" ] || [ "$how" = dry ] || return 0
    {
        echo "**The Pi's nightly run, $start to $end: $verdict**"
        echo
        echo "\`$line\`"
        [ -n "$prev" ] && printf '\nChanged since %s:%s\n' "$(basename "$prev")" "${changed:- nothing}"
        [ -n "$stale" ] && printf '\nNot updated (the clone as it was):%s\n' "$stale"
        printf '\nSmoke test:\n\n```text\n'
        cat "$run/smoke.txt"
        printf '```\n\n<details><summary>The build check (ci_build.sh --run)</summary>\n\n```text\n'
        grep -vE '^(Built from:|  (sdl|esp32))' "$run/ci.txt" | head -c 30000
        printf '```\n\n</details>\n\nOn the Pi: `%s`, `tools/nightly.sh --status`.\n' "$run"
    } | private > "$md"
    if [ "$how" = dry ]; then
        echo "nightly.sh: would start nightly-report.yml ($repo, $verdict, open issue: ${open:-none}) with $md"
        return 0
    fi
    gh workflow run nightly-report.yml -R "$repo" -f verdict="$verdict" -f line="$(echo "$line" | private)" -F report=@"$md" &&
        echo "nightly.sh: the issue's workflow started ($repo, $verdict)"
}

case ${1:-} in
--status)
    cat "$N/last.txt" 2> /dev/null || echo "nightly.sh: no night yet in $N"
    echo
    echo "The last nights:"
    tail -"$KEEP" "$N/history.txt" 2> /dev/null
    exit 0 ;;
--install)
    mkdir -p "$N" && sync sdlemu || { echo "nightly.sh: can't clone sdlemu into $N" >&2; exit 1; }
    line="30 2 * * * $N/sdlemu/tools/nightly.sh > $N/cron.log 2>&1"
    { crontab -l 2> /dev/null | grep -v 'sdlemu/tools/nightly\.sh'; echo "$line"; } | crontab - || exit 1
    echo "nightly.sh: in the crontab: $line"
    exit 0 ;;
'')
    mkdir -p "$N" && sync sdlemu || { echo "nightly.sh: can't bring $N/sdlemu to main" >&2; exit 1; }
    exec "$N/sdlemu/tools/nightly.sh" --run ;;
--run) shift ;;
*) sed -n '2,26p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac

here=$(cd "$(dirname "$0")/.." && pwd)
if [ "$here" != "$(cd "$N" 2> /dev/null && pwd)/sdlemu" ]; then
    # (ci_build.sh builds the trees beside its own sdlemu: these, not a working tree's)
    echo "nightly.sh --run: only the clones' own ($N/sdlemu/tools/nightly.sh)" >&2
    exit 2
fi
exec 9> "$N/.lock"
flock -n 9 || { echo "nightly.sh: a night's run is still going" >&2; exit 1; }

day=$(date +%F)
start=$(date '+%F %H:%M')
run=$N/runs/$day
rm -rf "$run"
mkdir -p "$run"
prev=$(ls -d "$N"/runs/*/ 2> /dev/null | grep -v "/$day/\$" | tail -1)

machines=$(sed -n 's/^MACHINES="\(.*\)"$/\1/p' "$here/tools/ci_build.sh")
repos="esp32emu"
for m in $machines; do
    case $m in
    tt) sibling=esp32ste ;;             # (the TT and the Falcon are esp32ste's core, ST_TT)
    *) sibling=esp32$m ;;
    esac
    case " $repos " in *" $sibling "*) ;; *) repos="$repos $sibling" ;; esac
    repos="$repos sdl$m"
done
stale=""
for r in $repos; do
    sync "$r" > "$run/sync-$r.log" 2>&1 || stale="$stale $r"
    [ -s "$run/sync-$r.log" ] || rm -f "$run/sync-$r.log"
done
for r in sdlemu $repos; do
    printf '%-14s %s\n' "$r" "$(git -C "$N/$r" log -1 --format='%h %cs %s' 2> /dev/null || echo '(missing)')"
done > "$run/commits.txt"
changed=""
if [ -n "$prev" ] && [ -f "$prev/commits.txt" ]; then
    changed=$(awk 'NR == FNR { was[$1] = $2; next } was[$1] != $2 { printf " %s", $1 }' "$prev/commits.txt" "$run/commits.txt")
fi

"$here/tools/ci_build.sh" --run --out "$N/builds" "$@" > "$run/ci.txt" 2>&1
ci=$?
mkdir -p "$run/ci"
cp "$N"/builds/*.log "$N"/builds/setup-*.png "$run/ci/" 2> /dev/null
python3 "$here/tools/smoke.py" --builds "$N/builds" --out "$run/smoke" "$@" > "$run/smoke.txt" 2>&1
smoke=$?

table='^[a-z0-9]+ +(ok|FAILED) +[0-9]+ +(ok|FAILED|-) '
built=$(grep -cE "$table" "$run/ci.txt")
bad=$(grep -E "$table" "$run/ci.txt" | awk '$2 != "ok" || $4 == "FAILED" { printf " %s", $1 }')
warnings=$(grep -E "$table" "$run/ci.txt" | awk '{ n += $3 } END { print n + 0 }')
count() { grep -cE "^[a-z0-9]+ +$1 " "$run/smoke.txt"; }
if [ $ci = 0 ] && [ $smoke = 0 ] && [ -z "$stale" ] && [ "$built" -gt 0 ]; then verdict=ok; else verdict=FAILED; fi
line="$start  $verdict  built and started $built${bad:+, failed:$bad}, $warnings warnings; smoke $(count ok) ok, $(count failed) failed, $(count skipped) skipped"
[ -n "$stale" ] && line="$line; not updated:$stale"
[ -n "$prev" ] && line="$line; changed:${changed:- nothing}"
end=$(date +%H:%M)
echo "$line" >> "$N/history.txt"
{
    echo "sdlemu nightly, $start to $end: $verdict"
    [ -n "$prev" ] && echo "Changed since $(basename "$prev"):${changed:- nothing}"
    [ -n "$stale" ] && echo "Not updated (the clone as it was):$stale"
    echo "Files: $run"
    echo
    cat "$run/ci.txt"
    echo
    echo "Smoke test:"
    cat "$run/smoke.txt"
} > "$N/last.txt"
ls -d "$N"/runs/*/ | head -n -"$KEEP" | xargs -r rm -rf
echo "$line"
issue
[ $verdict = ok ]
