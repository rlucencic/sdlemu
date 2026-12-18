<#
.SYNOPSIS
    win_build.ps1 [-Machines zx,cpc,...] [-Arch x64|arm64] [-Out DIR] [-Config Release]
                  [-Clone] [-Run] [-SdlVersion 3.4.22] [-SdlTtfVersion 3.2.2]

.DESCRIPTION
    Every sdl* machine (or those named: zx cpc cbm ...) built for Windows with
    Visual Studio's C compiler (cl.exe, through CMake's Visual Studio
    generator), each afresh in OUT\sdl<machine> (default
    %TEMP%\sdlemu-win-<arch>; the projects' own build folders untouched), its
    program in OUT\sdl<machine>\<Config>\ with SDL's DLLs beside it. The
    Windows side of tools/ci_build.sh.

    SDL 3 and SDL3_ttf: SDL's own VC development packages, downloaded once
    into sdlemu\.deps (x64 and ARM64 alike). zlib (the Spectrum's, Amiga's
    and Electron's): fetched by sdlemu's CMake (sdlemu_zlib()).

    Needs Visual Studio 2022 (17.5 or later) or 2026 with "Desktop development
    with C++" (and its ARM64 build tools for -Arch arm64), Git, and CMake
    3.21 or later (Visual Studio's own is found when none is on the PATH).

    -Clone  clones the repos missing beside sdlemu (esp32emu, the esp32
            siblings, the sdl projects from github.com/rlucencic, shallow)
    -Run    starts each machine built headless (SDL's offscreen video, no
            sound, no ROMs, scratch data and settings) and takes its setup
            screen through the console (OUT\setup-<machine>.png); it must
            draw it and quit
    Exit status 1 if a build or a run failed.

.EXAMPLE
    tools\win_build.ps1 -Machines zx
    C:\Users\...\AppData\Local\Temp\sdlemu-win-x64\sdlzx\Release\sdlzx.exe --help
#>
param(
    [string[]]$Machines = @(),
    [ValidateSet('x64', 'arm64')]
    [string]$Arch = $(if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'arm64' } else { 'x64' }),
    [string]$Out = '',
    [string]$Config = 'Release',
    [switch]$Clone,
    [switch]$Run,
    [string]$SdlVersion = '3.4.22',
    [string]$SdlTtfVersion = '3.2.2'
)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $PSScriptRoot            # sdlemu
$root = Split-Path -Parent $here                    # the folder the repos are in
$all = 'zx cpc cbm coco gs msx xl ste pc mac mac2 mac3 arc ami ql electron oric coupe pcw sun sgi'.Split(' ')
# sdltt (the TT and Falcon, esp32ste's core) where it's beside sdlemu: its
# repo is private, so not on GitHub's runners
if (Test-Path (Join-Path $root 'sdltt')) { $all += 'tt' }
$list = if ($Machines.Count) { $Machines | ForEach-Object { $_.Split(',') } | Where-Object { $_ } } else { $all }
foreach ($m in $list) {
    if ($all -notcontains $m) { throw "win_build.ps1: no machine $m ($($all -join ' '))" }
}
if (-not $Out) { $Out = Join-Path ([IO.Path]::GetTempPath()) "sdlemu-win-$Arch" }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path $Out).Path

# ---- The repos ----

function Sibling([string]$m) {
    if ($m -eq 'tt') { 'esp32ste' } else { "esp32$m" }  # (the TT and the Falcon are esp32ste's core)
}
$repos = [System.Collections.Generic.List[string]]@('sdlemu', 'esp32emu')
foreach ($m in $list) {
    foreach ($r in @((Sibling $m), "sdl$m")) {
        if (-not $repos.Contains($r)) { $repos.Add($r) }
    }
}
foreach ($r in $repos) {
    if (Test-Path (Join-Path $root $r)) { continue }
    if (-not $Clone) { throw "win_build.ps1: no $root\$r (-Clone clones it)" }
    git clone -q --depth 1 "https://github.com/rlucencic/$r" (Join-Path $root $r)
    if ($LASTEXITCODE) { throw "win_build.ps1: can't clone $r" }
}
Write-Host 'Built from:'
foreach ($r in $repos) {
    $c = git -C (Join-Path $root $r) log -1 --format='%h %cs %s' 2>$null
    Write-Host ('  {0,-14} {1}' -f $r, $(if ($c) { $c } else { '(not a git checkout)' }))
}

# ---- CMake: the PATH's, else Visual Studio's own ----

$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        $c = Join-Path "$vs" 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
        if ($vs -and (Test-Path $c)) { $cmake = $c }
    }
}
if (-not $cmake) { throw 'win_build.ps1: no CMake (install it, or Visual Studio with its C++ CMake tools)' }
Write-Host "$(& $cmake --version | Select-Object -First 1); $cmake"

# ---- SDL 3 and SDL3_ttf: SDL's VC packages, once ----

$deps = Join-Path $here '.deps'
New-Item -ItemType Directory -Force -Path $deps | Out-Null
function Get-Package([string]$repo, [string]$name, [string]$version) {
    $dir = Join-Path $deps "$name-$version"
    if (Test-Path (Join-Path $dir 'cmake')) { return $dir }
    $zip = Join-Path $deps "$name-devel-$version-VC.zip"
    $url = "https://github.com/libsdl-org/$repo/releases/download/release-$version/$name-devel-$version-VC.zip"
    Write-Host "Downloading $url"
    Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
    Expand-Archive -Path $zip -DestinationPath $deps -Force
    Remove-Item $zip
    if (-not (Test-Path (Join-Path $dir 'cmake'))) { throw "win_build.ps1: $zip had no $name-$version\cmake" }
    return $dir
}
$sdl = Get-Package 'SDL' 'SDL3' $SdlVersion
$ttf = Get-Package 'SDL_ttf' 'SDL3_ttf' $SdlTtfVersion
Write-Host "SDL $SdlVersion, SDL3_ttf $SdlTtfVersion ($deps)"
$platform = if ($Arch -eq 'arm64') { 'ARM64' } else { 'x64' }
$hostArch = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'arm64' } else { 'x64' }

# ---- A machine started headless: its setup screen through the console, then q ----

function Invoke-Machine([string]$m, [string]$exe) {
    $home_ = Join-Path $Out "home-$m"
    $png = Join-Path $Out "setup-$m.png"
    $log = Join-Path $Out "run-$m.log"
    $input_ = Join-Path $Out "in-$m.txt"
    Remove-Item -Recurse -Force $home_, $png -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path (Join-Path $home_ 'data'), (Join-Path $home_ 'AppData') | Out-Null
    [IO.File]::WriteAllText($input_, "window $png`nq`n")
    $saved = @{ APPDATA = $env:APPDATA; SDL_VIDEO_DRIVER = $env:SDL_VIDEO_DRIVER; SDL_AUDIO_DRIVER = $env:SDL_AUDIO_DRIVER }
    $env:APPDATA = Join-Path $home_ 'AppData'          # (its settings)
    $env:SDL_VIDEO_DRIVER = 'offscreen'
    $env:SDL_AUDIO_DRIVER = 'dummy'
    try {
        $p = Start-Process -FilePath $exe -ArgumentList @('--no-sound', '-p', '0', '-w', '0', '-d', (Join-Path $home_ 'data')) `
            -RedirectStandardInput $input_ -RedirectStandardOutput $log -RedirectStandardError "$log.err" `
            -NoNewWindow -PassThru
        if (-not $p.WaitForExit(60000)) {
            $p.Kill()
            Add-Content $log '(still running after 60 s: killed)'
            return $false
        }
        $p.WaitForExit()
    } finally {
        foreach ($k in $saved.Keys) {
            if ($null -eq $saved[$k]) {
                Remove-Item "env:$k" -ErrorAction SilentlyContinue
            } else {
                Set-Item "env:$k" $saved[$k]
            }
        }
    }
    Get-Content "$log.err" -ErrorAction SilentlyContinue | Add-Content $log
    Remove-Item "$log.err" -ErrorAction SilentlyContinue
    if ($p.ExitCode -ne 0) { Add-Content $log "(exit status $($p.ExitCode))" }
    $text = Get-Content $log -Raw -ErrorAction SilentlyContinue
    return ($p.ExitCode -eq 0) -and (Test-Path $png) -and ((Get-Item $png).Length -gt 0) -and
           ($text -match '(?m)^window ') -and ($text -match '(?m)^bye')
}

# ---- Each machine ----

$failed = @()
Write-Host ''
Write-Host ('{0,-9} {1,-7} {2,8} {3,-7} {4,6}' -f 'machine', 'build', 'warnings', 'run', 's')
foreach ($m in $list) {
    $t0 = Get-Date
    $dir = Join-Path $Out "sdl$m"
    $log = Join-Path $Out "build-$m.log"
    Remove-Item -Recurse -Force $dir -ErrorAction SilentlyContinue
    & $cmake -S (Join-Path $root "sdl$m") -B $dir -A $platform "-DCMAKE_PREFIX_PATH=$sdl;$ttf" *> $log
    $ok = $LASTEXITCODE -eq 0
    if ($ok) {
        & $cmake --build $dir --config $Config --parallel *>> $log
        $ok = $LASTEXITCODE -eq 0
    }
    $built = if ($ok) { 'ok' } else { $failed += "build-$m"; 'FAILED' }
    $warnings = @(Select-String -Path $log -Pattern ': warning [A-Z]+[0-9]+' | ForEach-Object { $_.Line -replace '\s*\[.*\]$', '' } |
                  Sort-Object -Unique).Count
    $ran = '-'
    if ($Run -and $ok) {
        $exe = Join-Path $dir "$Config\sdl$m.exe"
        if ($Arch -ne $hostArch -and $hostArch -eq 'x64') {
            $ran = 'skipped'                            # (an ARM64 program on an x64 Windows)
        } elseif (Invoke-Machine $m $exe) {
            $ran = 'ok'
        } else {
            $ran = 'FAILED'
            $failed += "run-$m"
        }
    }
    Write-Host ('{0,-9} {1,-7} {2,8} {3,-7} {4,6}' -f $m, $built, $warnings, $ran, [int]((Get-Date) - $t0).TotalSeconds)
}
foreach ($f in $failed) {
    Write-Host ''
    Write-Host "== ${f}: the end of $Out\$f.log"
    Get-Content (Join-Path $Out "$f.log") -Tail 25 -ErrorAction SilentlyContinue
}
if ($failed.Count) { exit 1 }
