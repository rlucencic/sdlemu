# tools/console.ps1 [-p port] 'cmd' ['@secs' | 'cmd' ...]
#
# console.sh for Windows: line commands to an sdl* emulator's console on the
# Pi (127.0.0.1:6400 there, through ssh; RPI5_HOST, default robert-pi5):
# '@n' waits n seconds between them (quoted: a bare @ is PowerShell's
# splatting), 'u' till the machine has typed what T gave it (the commands
# after it go once its answer has come); the answers come back at the end.
# E.g.
#   tools\console.ps1 'T 10 PRINT "HI"\n' '@4' 'T RUN\n' '@2' 's /tmp/a.png' i
#   tools\console.ps1 'T 10 PRINT "HI"\n' 'T RUN\n' u '@1' 's /tmp/a.png'
#Requires -Version 7.4
$port = 6400
$cmds = @($args | ForEach-Object { "$_" })
if ($cmds.Count -ge 2 -and $cmds[0] -eq '-p') {
    $port = [int]$cmds[1]
    $cmds = @($cmds | Select-Object -Skip 2)
}
function ConvertTo-ShellWord([string]$s) { "'" + $s.Replace("'", "'\''") + "'" }
$script = "exec 3<>/dev/tcp/127.0.0.1/$port || exit 1; "
foreach ($c in $cmds) {
    if ($c.StartsWith('@')) { $script += "sleep $(ConvertTo-ShellWord $c.Substring(1)); " }
    elseif ($c -eq 'u' -or $c.StartsWith('u ')) {
        $limit = $c.Substring(1).Trim()
        $wait = [int][math]::Floor([double]($limit ? $limit : '60')) + 5
        $script += "printf '%s\n' $(ConvertTo-ShellWord $c) >&3; "
        $script += 'while IFS= read -r -t ' + $wait + ' l <&3; do printf ''%s\n'' "$l"; ' +
            'case "$l" in typed|''no typing''|''still typing''*|''? u''*) break;; esac; done; '
    }
    else { $script += "printf '%s\n' $(ConvertTo-ShellWord $c) >&3; " }
}
$script += 'timeout 1 cat <&3; true'
ssh -o BatchMode=yes ($env:RPI5_HOST ? $env:RPI5_HOST : 'robert-pi5') $script
exit $LASTEXITCODE
