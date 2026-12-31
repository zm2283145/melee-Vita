param(
    [Parameter(Mandatory)][string]$Decomp,
    [Parameter(Mandatory)][string]$NgsInclude
)
$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot '..\..\build-vita\ngs-probe'
New-Item -ItemType Directory -Force $build | Out-Null
& arm-vita-eabi-gcc -std=gnu11 -O3 -fno-strict-aliasing -ffunction-sections -fdata-sections `
    -DVITA_MIXER -I "$PSScriptRoot\native" -I $NgsInclude `
    -isystem "$Decomp\libs\dolphin\include" -isystem "$Decomp\libs\doldecomp\include" `
    -I "$Decomp\libs\dolphin\src\dolphin\ax" -I "$Decomp\src" `
    "$PSScriptRoot\native\ngs_probe.c" '-Wl,-q,--gc-sections,-z,max-page-size=4096,-z,nocopyreloc' `
    -lSceNgsUser_stub -lSceSysmodule_stub -lScePower_stub -lSceProcessmgr_stub `
    -lSceLibKernel_stub -lSceIofilemgr_stub -o "$build\probe.elf"
if ($LASTEXITCODE) { throw 'Probe compilation failed' }
& vita-elf-create "$build\probe.elf" "$build\probe.velf"
if ($LASTEXITCODE) { throw 'Probe conversion failed' }
& vita-make-fself -c "$build\probe.velf" "$build\eboot.bin"
if ($LASTEXITCODE) { throw 'Probe SELF creation failed' }
& vita-mksfoex -s TITLE_ID=NGSPC0001 'NGS PCM probe' "$build\param.sfo"
if ($LASTEXITCODE) { throw 'Probe SFO creation failed' }
