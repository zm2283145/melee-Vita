param(
    [Parameter(Mandatory)][string]$Decomp,
    [string]$VitaSdk = $env:VITASDK,
    [switch]$BootDependencies,
    [switch]$BootDispatch,
    [switch]$ReferenceDisplay,
    [switch]$SceneLink
)

$ErrorActionPreference = 'Stop'
$revision = 'cf1955f4cc84b60289d83509cea5031749318946'
$build = [IO.Path]::GetFullPath("$PSScriptRoot\..\..\build-vita\native")
if ($ReferenceDisplay -and !$BootDispatch) { throw 'ReferenceDisplay requires BootDispatch' }
if ($SceneLink) {
    if ($BootDependencies -or $BootDispatch) { throw 'Select only one original startup target' }
    & python "$PSScriptRoot\native\scene_link.py" $Decomp $VitaSdk $revision "$build\scenes"
    if ($LASTEXITCODE) { throw 'Original scene build incomplete' }
    return
}
if ($BootDispatch -and $BootDependencies) { throw 'Select only one boot target' }
if ($ReferenceDisplay) { $build = "$build\reference" }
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

if ($BootDependencies -or $BootDispatch) {
    $target = if ($ReferenceDisplay) { '--reference-display' } elseif ($BootDispatch) { '--boot-dispatch' } else { '--boot-dependencies' }
    & python "$PSScriptRoot\native\scene_link.py" $Decomp $VitaSdk $revision $build $target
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
    # Keep the linked match small enough for the Windows vita-elf-create converter.
    '-std=c11', '-Os', '-flto', '-ffp-contract=off', '-Wall', '-Wextra', '-Werror',
    '-isystem', "$build\include", "$PSScriptRoot\native\main.c", "$build\transform.c",
    # Battlefield's largest quad batch contains 516 vertices.
    '-DGX_DECODE_BATCH_CAPACITY=516', "$PSScriptRoot\native\battlefield.c",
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
Invoke-Tool 'vita-mksfoex' @('-s', 'TITLE_ID=MLNAT0001', '-s', 'APP_VER=00.01',
    $title, "$build\param.sfo")
Invoke-Tool 'vita-pack-vpk' @('-s', "$build\param.sfo", '-b', "$build\eboot.bin",
    "$build\native.vpk")
Write-Output "$build\native.vpk"
