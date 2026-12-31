param(
    [Parameter(Mandatory)][string]$Decomp,
    [string]$VitaSdk = $env:VITASDK,
    [switch]$BootDependencies,
    [switch]$BootDispatch,
    [switch]$StockMovement,
    [switch]$ManualVsHardware,
    [switch]$ClassicSmoke,
    [switch]$ClassicBenchmark,
    [switch]$AdventureBenchmark,
    [ValidateSet('control','pooled')][string]$MenuHandoff,
    [switch]$StadiumBenchmark,
    [switch]$StadiumProfile,
    [switch]$StadiumMotion,
    [switch]$StadiumAngles,
    [switch]$StadiumConcat,
    [switch]$StadiumHot,
    [switch]$StadiumCpu,
    [ValidateSet('before','after')][string]$StadiumPrep,
    [switch]$Stadium480,
    [switch]$Stadium480Check,
    [ValidateSet('480','408','480-check','408-check')][string]$StadiumFast,
    [ValidateSet('control','solo','refract','combined')][string]$StadiumCloak,
    [switch]$TraceMatch,
    [switch]$StadiumBurst,
    [switch]$DebugFrameDump,
    [switch]$ReferenceDisplay,
    [switch]$SceneLink
)

$ErrorActionPreference = 'Stop'
$revision = 'cf1955f4cc84b60289d83509cea5031749318946'
$build = [IO.Path]::GetFullPath("$PSScriptRoot\..\..\build-vita\native")
if ($StadiumPrep) { $StadiumPrep = $StadiumPrep.ToLowerInvariant() }
$diagnostics = @($StadiumProfile, $StadiumMotion, $StadiumAngles, $StadiumConcat, $StadiumHot,
                 $StadiumCpu, $Stadium480, $Stadium480Check, [switch]([bool]$StadiumPrep),
                 [switch]([bool]$StadiumFast)) |
    Where-Object { $_.IsPresent }
if (@($diagnostics).Count -gt 1) {
    throw 'Select only one Stadium diagnostic'
}
if ($diagnostics) { $StadiumBenchmark = $true }
if ($StadiumCloak) {
    if ($StadiumBenchmark) { throw 'Select either StadiumCloak or StadiumBenchmark' }
    $StadiumCloak = $StadiumCloak.ToLowerInvariant()
    $StadiumBenchmark = $true
}
if ($StadiumBenchmark) {
    if ($TraceMatch -or $StadiumBurst) { throw 'StadiumBenchmark uses the untraced manual renderer' }
    $ManualVsHardware = $true
}
if ($MenuHandoff) {
    if ($StadiumBenchmark -or $TraceMatch -or $StadiumBurst) { throw 'MenuHandoff requires an isolated manual build' }
    $MenuHandoff = $MenuHandoff.ToLowerInvariant()
    $ManualVsHardware = $true
}
if ($ClassicBenchmark) {
    if ($ManualVsHardware -or $ClassicSmoke -or $AdventureBenchmark) { throw 'ClassicBenchmark requires a separate build' }
    $ClassicSmoke = $true
}
if ($AdventureBenchmark) {
    if ($ManualVsHardware -or $ClassicSmoke -or $StadiumBenchmark -or $TraceMatch -or $MenuHandoff) {
        throw 'AdventureBenchmark requires a separate build'
    }
    $ManualVsHardware = $true
}
if ($ClassicSmoke) {
    if ($StadiumBenchmark -or $TraceMatch -or $MenuHandoff) { throw 'ClassicSmoke requires an isolated manual build' }
    $ManualVsHardware = $true
}
if ($ManualVsHardware) { $StockMovement = $true }
if ($TraceMatch -and !$ManualVsHardware) { throw 'TraceMatch requires ManualVsHardware' }
if ($StadiumBurst -and !$TraceMatch) { throw 'StadiumBurst requires TraceMatch' }
if ($StadiumBurst) { $build = "$build\stadium-burst" }
if ($DebugFrameDump -and ($ManualVsHardware -or $SceneLink)) {
    throw 'Frame dumps require an isolated diagnostic target'
}
if ($DebugFrameDump) { $build = "$build\debug-frame-dump" }
if ($StockMovement -and ($BootDispatch -or $BootDependencies -or $ReferenceDisplay -or $SceneLink)) {
    throw 'StockMovement is a separate original callback target'
}
if ($ReferenceDisplay -and !$BootDispatch) { throw 'ReferenceDisplay requires BootDispatch' }
if ($SceneLink) {
    if ($BootDependencies -or $BootDispatch) { throw 'Select only one original startup target' }
    & python "$PSScriptRoot\native\scene_link.py" $Decomp $VitaSdk $revision "$build\scenes"
    if ($LASTEXITCODE) { throw 'Original scene build incomplete' }
    return
}
if ($BootDispatch -and $BootDependencies) { throw 'Select only one boot target' }
if ($ReferenceDisplay) { $build = "$build\reference" }
elseif ($StadiumCloak) { $build = "$build\stadium-cloak-$StadiumCloak" }
elseif ($StadiumProfile) { $build = "$build\stadium-profile" }
elseif ($StadiumMotion) { $build = "$build\stadium-motion" }
elseif ($StadiumAngles) { $build = "$build\stadium-angles" }
elseif ($StadiumConcat) { $build = "$build\stadium-concat" }
elseif ($StadiumHot) { $build = "$build\stadium-hot" }
elseif ($StadiumCpu) { $build = "$build\stadium-cpu" }
elseif ($StadiumPrep) { $build = "$build\stadium-prep-$StadiumPrep" }
elseif ($Stadium480) { $build = "$build\stadium-480" }
elseif ($Stadium480Check) { $build = "$build\stadium-480-check" }
elseif ($StadiumFast) { $build = "$build\stadium-fast-$StadiumFast" }
elseif ($StadiumBenchmark) { $build = "$build\stadium-benchmark" }
elseif ($MenuHandoff) { $build = "$build\menu-$MenuHandoff" }
elseif ($AdventureBenchmark) { $build = "$build\trophy-visual" }
elseif ($ClassicBenchmark) { $build = "$build\classic-benchmark" }
elseif ($ClassicSmoke) { $build = "$build\classic-smoke" }
elseif ($ManualVsHardware) { $build = "$build\manual-vs" }
elseif ($StockMovement) { $build = "$build\stock-link" }
elseif ($BootDispatch) { $build = "$build\dispatch" }
elseif ($BootDependencies) { $build = "$build\boot" }
New-Item -ItemType Directory -Force "$build\include\dolphin" | Out-Null

function Read-Source([string]$Path) {
    $lines = git -C $Decomp show "${revision}:$Path"
    if ($LASTEXITCODE) { throw "Cannot read $Path at $revision" }
    $lines -join "`n"
}

function Invoke-Tool([string]$Name, [string[]]$Arguments) {
    & "$VitaSdk\bin\$Name.exe" @Arguments
    if ($LASTEXITCODE) { throw "$Name failed with exit code $LASTEXITCODE" }
}

if ($BootDependencies -or $BootDispatch -or $StockMovement) {
    $target = if ($StockMovement) { '--stock-link' } elseif ($ReferenceDisplay) { '--reference-display' } elseif ($BootDispatch) { '--boot-dispatch' } else { '--boot-dependencies' }
    if ($ManualVsHardware) { $target = '--manual-vs-hardware' }
    $extra = @()
    if ($MenuHandoff) { $extra += @('--menu-handoff', $MenuHandoff) }
    if ($StadiumBenchmark) { $extra += '--stadium-benchmark' }
    if ($StadiumProfile) { $extra += '--stadium-profile' }
    if ($StadiumMotion) { $extra += '--stadium-motion' }
    if ($StadiumAngles) { $extra += '--stadium-angles' }
    if ($StadiumConcat) { $extra += '--stadium-concat' }
    if ($StadiumHot) { $extra += '--stadium-hot' }
    if ($StadiumCpu) { $extra += '--stadium-cpu' }
    if ($StadiumPrep) { $extra += @('--stadium-prep', $StadiumPrep) }
    if ($Stadium480) { $extra += '--stadium-480' }
    if ($Stadium480Check) { $extra += '--stadium-480-check' }
    if ($StadiumFast) { $extra += @('--stadium-fast', $StadiumFast) }
    if ($StadiumCloak) { $extra += @('--stadium-cloak', $StadiumCloak) }
    if ($TraceMatch) { $extra += '--trace-match' }
    if ($StadiumBurst) { $extra += '--stadium-burst' }
    if ($DebugFrameDump) { $extra += '--debug-frame-dump' }
    $linker = if ($StockMovement) { 'native\match\scene_link.py' } else { 'native\scene_link.py' }
    & python "$PSScriptRoot\$linker" $Decomp $VitaSdk $revision $build $target @extra
    if ($LASTEXITCODE) { throw 'Boot dependency build failed' }
    $title = 'Original Boot Dependency Test'
} else {
$title = 'Native Geometry Probe'
foreach ($header in 'dolphin/mtx.h', 'dolphin/types.h', 'cmath.h') {
    [IO.File]::WriteAllText("$build\include\$header", (Read-Source "libs/dolphin/include/$header"))
}

# Extract only scalar functions; the same units contain PowerPC assembly.
function Get-Scalar([string]$Source, [string]$Name) {
    $body = [regex]::Match($Source, "(?ms)^(?:void|u32) $Name\(.*?^}")
    if (!$body.Success) { throw "Missing $Name source boundary" }
    $body.Value
}

$prefix = @'
#include <dolphin/mtx.h>
#include <assert.h>
#include <math.h>
#define ASSERTMSGLINE(line, condition, message) assert(condition)
'@
$matrix = Read-Source 'libs/dolphin/src/dolphin/mtx/mtx.c'
$functions = @(
    $prefix
    Get-Scalar (Read-Source 'libs/dolphin/src/dolphin/mtx/mtxvec.c') 'C_MTXMultVec'
    Get-Scalar $matrix 'C_MTXCopy'
    Get-Scalar $matrix 'C_MTXInvXpose'
    Get-Scalar $matrix 'C_MTXConcat'
    Get-Scalar (Read-Source 'src/sysdolphin/baselib/mtx.c') 'HSD_MtxSRT'
)
[IO.File]::WriteAllText("$build\transform.c", ($functions -join "`n"))

$collision = Read-Source 'src/melee/ft/ftcoll.c'
$kb = [regex]::Match($collision, '(?ms)^static inline s32 ftColl_GetDamageCount\(.*?^float ftColl_80079AB0\(.*?^}')
if (!$kb.Success) { throw 'Missing fighter knockback source boundary' }
[IO.File]::WriteAllText("$build\include\knockback.inc", $kb.Value)

Invoke-Tool 'arm-vita-eabi-gcc' @(
    if ($DebugFrameDump) { '-DVITA_DEBUG_FRAME_DUMP' }
    # Keep the linked match small enough for the Windows vita-elf-create converter.
    '-std=c11', '-Os', '-flto', '-ffp-contract=off', '-Wall', '-Wextra', '-Werror',
    '-isystem', "$build\include", "$PSScriptRoot\native\main.c", "$build\transform.c",
    "$PSScriptRoot\native\battlefield.c",
    "$PSScriptRoot\native\fighter.c", "$PSScriptRoot\native\jab.c", "$PSScriptRoot\native\overlay.c",
    "$PSScriptRoot\native\match.c",
    "$PSScriptRoot\gx_decoder.c", "$PSScriptRoot\texture_decoder.c",
    "$PSScriptRoot\figatree.c", '-lmbedcrypto',
    '-Wl,-q', '-Wl,-z,max-page-size=4096', '-Wl,--gc-sections', '-Wl,-z,nocopyreloc', '-lvita2d', '-lSceGxm_stub',
    '-lSceDisplay_stub', '-lSceCtrl_stub', '-lSceAppMgr_stub', '-lSceCommonDialog_stub', '-lm',
    '-lSceSysmem_stub', '-lSceLibKernel_stub', '-lSceIofilemgr_stub', '-lSceProcessmgr_stub',
    '-o', "$build\native.elf"
)
}
Invoke-Tool 'vita-elf-create' @("$build\native.elf", "$build\native.velf")
Invoke-Tool 'vita-make-fself' @('-c', "$build\native.velf", "$build\eboot.bin")
$id = 'MLNAT0001'
if ($ManualVsHardware) {
    $id = 'MLVSM0001'
    $title = 'Manual VS 01'
}
Invoke-Tool 'vita-mksfoex' @('-s', "TITLE_ID=$id", '-s', 'APP_VER=00.01',
    $title, "$build\param.sfo")
Invoke-Tool 'vita-pack-vpk' @('-s', "$build\param.sfo", '-b', "$build\eboot.bin",
    "$build\native.vpk")
Write-Output "$build\native.vpk"
