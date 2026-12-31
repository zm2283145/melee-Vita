# Melee for PS Vita: native GXM rewrite

`main` is an experimental PS Vita port of Super Smash Bros. Melee. It compiles
game code for the Vita's ARM CPU and draws menus and matches with GXM, the
Vita graphics API. Start with **Manual VS** for an interactive build.

Looking for an older release or its installation instructions? See
[`vita-port`](https://github.com/zm2283145/melee-Vita/tree/vita-port).
Those packages, update instructions and saves are not a compatibility guide
for this rewrite.

## Build Manual VS on Windows

Use PowerShell, Git, Python 3.12 or newer (`python` on `PATH`) and a Windows
[VitaSDK](https://vitasdk.org/) installation with the ARM toolchain, packaging
tools, **vita2d** and **TurboJPEG**. The pause-button generator uses Pillow
and Windows Arial Bold (`C:\Windows\Fonts\arialbd.ttf`).

You also need a separate Git clone of [doldecomp/melee](https://github.com/doldecomp/melee)
containing commit `cf1955f4cc84b60289d83509cea5031749318946`. A source ZIP
won't work: the build reads that commit with `git archive`, not the checked-out
files. You don't need a disc image to compile.

From a directory where you want both repositories, run:

```powershell
git clone --branch main https://github.com/zm2283145/melee-Vita.git
git clone https://github.com/doldecomp/melee.git melee-decomp
$Decomp = (Resolve-Path .\melee-decomp).Path
Set-Location .\melee-Vita
$env:VITASDK = 'C:\vitasdk'  # Change to your SDK directory.
$env:Path = "$env:VITASDK\bin;$env:Path"
python -m pip install Pillow
.\platforms\vita\build-native.ps1 -Decomp $Decomp -ManualVsHardware
```

The script creates **`build-vita\native\manual-vs\native.vpk`**. It does not
install anything. Omitting `-ManualVsHardware` builds a geometry probe instead.

## Run on a homebrew-enabled Vita

1. Back up your saves. Copy your own uncompressed NTSC-U 1.02 disc image
   (GALE01, revision 2) to **`ux0:data/melee/GALE01.iso`**. The VPK contains
   no disc image. Renaming a compressed image does not convert it.
2. Copy `native.vpk` to the Vita and install it with VitaShell. Manual VS
   and several diagnostic packages share title ID `MLVSM0001`; installing
   one can replace another.
3. Launch **Manual VS 01**. Choose **VS Mode → Melee**, then select fighters
   and a stage. Cross maps to A, Circle to B, Square/Triangle to X/Y, and
   Select to Z. Start and the shoulder buttons map to their namesakes.

The manual build stores its virtual memory card in `ux0:data/MLVSM0001-card/`
and writes diagnostics to `ux0:data/MLVSM0001.txt`.

## What to expect

The interactive path includes the opening movie, menus, character and stage
selection, VS matches and results. Training and the opening rounds of Classic
are experimental. Scripted benchmarks can force transitions and KOs; they
do not demonstrate that a mode can be completed by hand. Expect rendering
errors, audio dropouts, variable frame rates and possible crashes.

See the [native build and test guide](platforms/vita/README.md) for the
source layout, disc-backed regression test, Vita3K probes and benchmarks.

## Credits and licensing

Thanks to the [Melee decompilation](https://github.com/doldecomp/melee),
[melee-pc](https://github.com/999sian/melee-pc), VitaSDK, vita2d and Vita
homebrew contributors. [Pause-button artwork credits](platforms/vita/assets/buttons/README.txt).
This project is not affiliated with Nintendo, HAL Laboratory or Sony.
The port's GPL does not cover the decompiled game code or disc assets.
Read [LICENSE.md](LICENSE.md) and [COPYING](COPYING) before redistributing.
