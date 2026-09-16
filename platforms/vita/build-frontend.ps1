param(
    [string]$VitaSdk = $env:VITASDK,
    [string]$BuildDirectory = "$PSScriptRoot/../../build-vita/frontend",
    # Extra preprocessor defines for test builds, e.g.
    # -Defines MELEE_VITA_FRONTEND_AUTOSTART_MOVIE
    [string[]]$Defines = @()
)

$ErrorActionPreference = 'Stop'
if (-not $VitaSdk) {
    throw 'VITASDK is not set. Pass -VitaSdk or set the VITASDK environment variable.'
}

$build = [System.IO.Path]::GetFullPath($BuildDirectory)
$frontend = Join-Path $PSScriptRoot 'frontend'
$livearea = Join-Path $PSScriptRoot 'livearea'
$debugger = 'D:/Claude/VitaDebugger'
$kubridgeStub = Join-Path $PSScriptRoot '../../build-vita/kubridge-build/libkubridge_stub.a'
if (-not (Test-Path -LiteralPath $kubridgeStub)) {
    throw "kuBridge stub archive was not found at $kubridgeStub"
}
New-Item -ItemType Directory -Force -Path $build | Out-Null

function Invoke-Tool([string]$Name, [string[]]$Arguments) {
    $tool = Join-Path $VitaSdk "bin/$Name.exe"
    & $tool @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Name failed with exit code $LASTEXITCODE"
    }
}

$mainObject = Join-Path $build 'frontend_main.o'
$cardObject = Join-Path $build 'memory_card_scene.o'
$movieObject = Join-Path $build 'opening_movie.o'
$openingAudioObject = Join-Path $build 'opening_audio.o'
$openingJpegHwObject = Join-Path $build 'opening_jpeg_hw.o'
$nativeSaveObject = Join-Path $build 'native_save.o'
$menuSfxObject = Join-Path $build 'menu_sfx.o'
$assetsObject = Join-Path $build 'game_scene_assets.o'
$gameTextObject = Join-Path $build 'game_text.o'
$sceneObject = Join-Path $build 'scene_asset.o'
$gxObject = Join-Path $build 'gx_decoder.o'
$atlasObject = Join-Path $build 'texture_atlas.o'
$textureObject = Join-Path $build 'texture_decoder.o'
$logObject = Join-Path $build 'vita_log.o'
$elf = Join-Path $build 'melee_vita.elf'
$velf = Join-Path $build 'melee_vita.velf'
$eboot = Join-Path $build 'eboot.bin'
$sfo = Join-Path $build 'param.sfo'
$vpk = Join-Path $build 'melee-vita.vpk'

$commonCompile = @(
    '-std=c11', '-O2', '-g3', '-Wall', '-Wextra', '-Werror',
    '-I', $PSScriptRoot, '-I', $frontend, '-I', $debugger
) + @($Defines | ForEach-Object { "-D$_" })
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'frontend_main.c'), '-o', $mainObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'memory_card_scene.c'), '-o', $cardObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'opening_movie.c'), '-o', $movieObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'opening_audio.c'), '-o', $openingAudioObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'opening_jpeg_hw.c'), '-o', $openingJpegHwObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'native_save.c'), '-o', $nativeSaveObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'menu_sfx.c'), '-o', $menuSfxObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'game_scene_assets.c'), '-o', $assetsObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'game_text.c'), '-o', $gameTextObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $frontend 'scene_asset.c'), '-o', $sceneObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $PSScriptRoot 'gx_decoder.c'), '-o', $gxObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $PSScriptRoot 'texture_atlas.c'), '-o', $atlasObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $PSScriptRoot 'texture_decoder.c'), '-o', $textureObject
))
Invoke-Tool 'arm-vita-eabi-gcc' ($commonCompile + @(
    '-c', (Join-Path $PSScriptRoot 'vita_log.c'), '-o', $logObject
))

Invoke-Tool 'arm-vita-eabi-gcc' @(
    '-Wl,-q', '-Wl,-z,nocopyreloc', '-Wl,--defsym=__sce_headroom=0x1000',
    $mainObject, $cardObject, $movieObject, $openingAudioObject,
    $openingJpegHwObject, $nativeSaveObject, $menuSfxObject,
    $assetsObject, $gameTextObject,
    $sceneObject, $gxObject,
    $atlasObject, $textureObject, $logObject, "$debugger/libuvdb.a",
    $kubridgeStub,
    '-lvita2d', '-lSceGxm_stub', '-lSceDisplay_stub', '-lSceCtrl_stub',
    '-lScePgf_stub', '-lSceAppMgr_stub', '-lSceCommonDialog_stub',
    '-lSceAudio_stub', '-lSceJpeg_stub', '-lturbojpeg',
    '-lSceKernelThreadMgr_stub', '-lSceProcessmgr_stub', '-lSceSysmem_stub',
    '-lSceLibKernel_stub', '-lSceNet_stub', '-lSceNetCtl_stub',
    '-lSceNetPs_stub', '-lSceSysmodule_stub', '-pthread', '-lm',
    '-o', $elf
)
Invoke-Tool 'vita-elf-create' @($elf, $velf)
Invoke-Tool 'vita-make-fself' @('-c', $velf, $eboot)
Invoke-Tool 'vita-mksfoex' @(
    '-s', 'TITLE_ID=MLVITA001', '-s', 'APP_VER=00.01',
    'Melee Vita', $sfo
)
Invoke-Tool 'vita-pack-vpk' @(
    '-s', $sfo, '-b', $eboot,
    '-a', "$(Join-Path $livearea 'icon0.png')=sce_sys/icon0.png",
    '-a', "$(Join-Path $livearea 'pic0.png')=sce_sys/pic0.png",
    '-a', "$(Join-Path $livearea 'bg.png')=sce_sys/livearea/contents/bg.png",
    '-a', "$(Join-Path $livearea 'startup.png')=sce_sys/livearea/contents/startup.png",
    '-a', "$(Join-Path $livearea 'template.xml')=sce_sys/livearea/contents/template.xml",
    $vpk
)

Write-Output $vpk
