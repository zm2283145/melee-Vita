param(
    [Parameter(Mandatory)][string]$Decomp,
    [string]$VitaSdk = $env:VITASDK
)

$ErrorActionPreference = 'Stop'
$revision = 'cf1955f4cc84b60289d83509cea5031749318946'
$build = [IO.Path]::GetFullPath("$PSScriptRoot\..\..\build-vita\native")
New-Item -ItemType Directory -Force "$build\include\dolphin" | Out-Null

function Read-Source([string]$Path) {
    $lines = git -C $Decomp show "${revision}:libs/dolphin/$Path"
    if ($LASTEXITCODE) { throw "Cannot read $Path at $revision" }
    $lines -join "`n"
}

function Invoke-Tool([string]$Name, [string[]]$Arguments) {
    & "$VitaSdk\bin\$Name.exe" @Arguments
    if ($LASTEXITCODE) { throw "$Name failed with exit code $LASTEXITCODE" }
}

foreach ($header in 'dolphin/mtx.h', 'dolphin/types.h', 'cmath.h') {
    [IO.File]::WriteAllText("$build\include\$header", (Read-Source "include/$header"))
}

# The next function in this pinned unit is Metrowerks PowerPC assembly.
$source = Read-Source 'src/dolphin/mtx/mtxvec.c'
$start = $source.IndexOf('void C_MTXMultVec(')
$end = $source.IndexOf('asm void PSMTXMultVec(')
if ($start -lt 0 -or $end -le $start) { throw 'Missing C_MTXMultVec source boundary' }
$prefix = @'
#include <dolphin/mtx.h>
#include <assert.h>
#define ASSERTMSGLINE(line, condition, message) assert(condition)
'@
[IO.File]::WriteAllText("$build\transform.c", "$prefix`n" + $source.Substring($start, $end - $start))

Invoke-Tool 'arm-vita-eabi-gcc' @(
    '-std=c11', '-O2', '-ffp-contract=off', '-Wall', '-Wextra', '-Werror',
    '-isystem', "$build\include", "$PSScriptRoot\native\main.c", "$build\transform.c",
    '-Wl,-q', '-Wl,-z,nocopyreloc', '-lvita2d', '-lSceGxm_stub',
    '-lSceDisplay_stub', '-lSceAppMgr_stub', '-lSceCommonDialog_stub', '-lm',
    '-lSceSysmem_stub', '-lSceLibKernel_stub', '-lSceIofilemgr_stub', '-lSceProcessmgr_stub',
    '-o', "$build\native.elf"
)
Invoke-Tool 'vita-elf-create' @("$build\native.elf", "$build\native.velf")
Invoke-Tool 'vita-make-fself' @('-c', "$build\native.velf", "$build\eboot.bin")
Invoke-Tool 'vita-mksfoex' @('-s', 'TITLE_ID=MLNAT0001', '-s', 'APP_VER=00.01',
    'Native Geometry Probe', "$build\param.sfo")
Invoke-Tool 'vita-pack-vpk' @('-s', "$build\param.sfo", '-b', "$build\eboot.bin",
    "$build\native.vpk")
Write-Output "$build\native.vpk"
