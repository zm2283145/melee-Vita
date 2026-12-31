# Licensing

This repository contains code under three different situations. Read all
three before redistributing any part of it.

## 1. Game code — NOT licensed

The scene overrides in `src/melee/gm/` and the game sources read from a
separate [doldecomp/melee](https://github.com/doldecomp/melee) checkout
derive from Super Smash Bros. Melee.

Super Smash Bros. Melee is copyright Nintendo / HAL Laboratory. The upstream
decompilation project publishes no license, and neither this repository nor
its authors can grant one. **No permission to copy, modify or redistribute
this code is offered or implied.**

The GPL in `COPYING` does not, and cannot, apply to this code. Because these
files cannot be relicensed, the repository as a whole is not distributable
under the GPL — only the port code in section 2 is.

The disc image is not distributed here. Users must supply their own copy
for runtime assets such as textures, audio and models.

## 2. Port code — GPL-3.0-or-later

This license covers original port work in `platforms/vita/`, not the game
code described above or third-party materials.

    Copyright (C) 2026 the melee-pc contributors

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <https://www.gnu.org/licenses/>.

The full text is in [`COPYING`](COPYING).

## 3. Third-party components

- The pause-button icons are credited to ConsoleMods Wiki contributors.
  See the [artwork attribution and terms](platforms/vita/assets/buttons/README.txt).
- External tools and libraries, including VitaSDK, vita2d and TurboJPEG,
  retain their own licenses.
