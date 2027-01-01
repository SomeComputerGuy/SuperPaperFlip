<p align="center"><img src="docs/banner.jpg" alt="Super Paper Flip" width="760"></p>

<h1 align="center">SuperPaperFlip</h1>

<p align="center">
Super Paper Mario, from your own Wii disc,<br>
on Android, Windows, Linux and Mac.
</p>

<div align="center">

[<img src="https://img.shields.io/github/v/release/SomeComputerGuy/SuperPaperFlip?include_prereleases&style=for-the-badge&label=Newest%20version" alt="Newest version" height="28">](https://github.com/SomeComputerGuy/SuperPaperFlip/releases) [<img src="https://img.shields.io/github/downloads/SomeComputerGuy/SuperPaperFlip/total?style=for-the-badge&label=Downloads" alt="Total downloads" height="28">](https://github.com/SomeComputerGuy/SuperPaperFlip/releases) [<img src="https://img.shields.io/badge/Obtainium-Add%20to%20Obtainium-blueviolet?style=for-the-badge&logo=android" alt="Add to Obtainium" height="28">](https://apps.obtainium.imranr.dev/redirect?r=obtainium://app/%7B%22id%22%3A%22io.github.somecomputerguy.superpaperflip%22%2C%22url%22%3A%22https%3A%2F%2Fgithub.com%2FSomeComputerGuy%2FSuperPaperFlip%22%2C%22author%22%3A%22SomeComputerGuy%22%2C%22name%22%3A%22SuperPaperFlip%22%2C%22additionalSettings%22%3A%22%7B%5C%22includePrereleases%5C%22%3Atrue%2C%5C%22autoApkFilterByArch%5C%22%3Atrue%7D%22%7D)

</div>

- **Native port:** runs the game's own code, translated on your device.
- **Every release:** the game starts from all eight Wii discs (USA, Europe, Japan and Korea).

> [!IMPORTANT]
> **This is a release candidate for 0.1.0.** Official testing begins in the week of January 4, 2027.
> Expect bugs, and back up your save. You can try it already: [get the newest version](https://github.com/SomeComputerGuy/SuperPaperFlip/releases).

## Legal

SuperPaperFlip is an unofficial fan project. It is not affiliated with, endorsed by or sponsored by Nintendo or Intelligent Systems. "Super Paper Mario", "Wii" and related names are trademarks of their owners and are used here only to say which game this software works with.

This repository contains no files of the game: no executables, no recompiled or disassembled game code, no textures, models or audio, and no console keys. It contains only the tools and the runtime that run the game from files you supply.

SuperPaperFlip is only for playing a copy of the game that you own and dumped yourself from your own disc or console. We do not condone piracy and will not help anyone obtain the game.

All artwork in this repository, including the app icon, was made for this project. The app redraws the game's pictures on your device from your own copy.

## Installation

<details>
<summary><b>1. Get your game file</b></summary>

- Make a disc image from your own disc. [This guide shows how](https://wii.hacks.guide/dump-games.html).
- **Formats:** RVZ, WBFS, ISO, WIA, CISO, GCZ and NFS, also inside a zip, RAR, 7z or tar file.
- **Versions:** USA (Rev 0, 1, 2), Europe (Rev 0, 1), Japan (Rev 0, 1) and Korea.

</details>

<details>
<summary><b>2. Download the app</b></summary>

Get it from the [releases page](https://github.com/SomeComputerGuy/SuperPaperFlip/releases):

| Your device | File | Needs |
| --- | --- | --- |
| Android phone, handheld or TV box | `arm64-v8a` .apk | Android 11 |
| Android with an Intel or AMD processor | `x86_64` .apk | Android 11 |
| Windows PC | `windows-x86_64` .zip | |
| Windows PC with an ARM processor | `windows-aarch64` .zip | Windows 11 |
| Linux PC | `linux-x86_64` .AppImage, .flatpak or .tar.gz | Ubuntu 22.04 or as new |
| Linux on ARM | `linux-aarch64` .AppImage, .flatpak or .tar.gz | Ubuntu 22.04 or as new |
| Steam Deck | `linux-x86_64` .flatpak | |
| Mac with Apple silicon | `macos-arm64` .zip | macOS 13.3 |
| Mac with an Intel processor | `macos-x86_64` .zip | macOS 13.3 |

- Every device needs Vulkan 1.1.
- The Mac files are added to a release a little later.
- You can also [build it yourself](docs/BUILD.md).

</details>

<details>
<summary><b>3. Start it</b></summary>

- **Android:** install the APK and open it. On a TV you need a controller to play.
- **Windows:** unpack the whole folder and start `SuperPaperFlip.exe`. If a blue warning appears, choose **More info**, then **Run anyway**.
- **Linux:** make the AppImage executable and start it, or install the .flatpak file with your software center.
- **Steam Deck:**
  1. In **Desktop Mode**, open the .flatpak file and choose **Install**.
  2. Right-click SuperPaperFlip in the app menu and choose **Add to Steam**.
  3. Start it in **Game Mode**, under **Non-Steam**.
- **Mac:** unpack it and open `SuperPaperFlip`. macOS blocks it the first time: click **Done**, then choose **Open Anyway** in **System Settings > Privacy & Security**.

</details>

<details>
<summary><b>4. Pick your game and play</b></summary>

- Choose your disc image. On a computer you can also drop it on the window.
- The app prepares the game once. This takes 12 to 22 minutes on a Shield TV Pro.
- Then it redraws the pictures for large screens, which needs about 2 GB. You can play and let it go on later.

</details>

<details>
<summary><b>Saves and updates</b></summary>

- **To update,** install the new version over the old one. Your game, saves and settings stay.
- **Back up your save** in the options, or copy the `save` folder:

| System | Folder |
| --- | --- |
| Android | `Android/data/io.github.somecomputerguy.superpaperflip/files` |
| Windows | `%LOCALAPPDATA%\SuperPaperFlip\data` |
| Linux | `~/.local/share/superpaperflip` |
| Flatpak | `~/.var/app/io.github.somecomputerguy.superpaperflip/data/superpaperflip` |
| Mac | `~/Library/Application Support/SuperPaperFlip` |

- Save in the game before you update. Save states from an older version may not load.
- **To keep everything on a USB drive,** make an empty folder called `portable` next to the program (not with the Flatpak).

</details>

> [!WARNING]
> **Android:** uninstalling the app deletes your save too, unless you tell Android to keep the data.

## Features

- **Up to 4K**, with the game's pictures redrawn for large screens
- **60 fps**, or 120, 180 and 240 fps on a display that can show it
- **Two screens:** a map and the HUD on the lower one
- **Controller, touch, or keyboard and mouse**, every button can be changed
- **Save states**, backups, and saves from Dolphin or a Wii
- **Mods, challenges and cheats**
- **Every language** of your disc

See the [full list](docs/FEATURES.md).

## Controls

<details>
<summary><b>Controller</b></summary>

| Does | Wii Remote | Nintendo | Xbox | PlayStation |
| --- | --- | --- | --- | --- |
| Move | D-pad | Left stick or D-pad | Left stick or D-pad | Left stick or D-pad |
| Jump, "yes" | 2 | A | A | Cross |
| Use your Pixl, "no" | 1 | B | B | Circle |
| Flip between 2D and 3D | A | X or R | X or RB | Square or R1 |
| Quick menu | 1 and 2 | Y | Y | Triangle |
| Shake | Shake | ZL or ZR | LT or RT | L2 or R2 |
| Point | Point | Right stick | Right stick | Right stick |
| The game's menu | + | − | Select | Create or Select |
| Options | | + | Start | Options or Start |

- Hold the flip button to run scenes faster.

</details>

<details>
<summary><b>Touch</b></summary>

- The buttons have the names of the Wii Remote's. Touch beside them to point at the picture.
- Move, resize or hide each button with **Edit on-screen layout**.

</details>

<details>
<summary><b>Keyboard and mouse</b></summary>

| Key | On the Wii Remote |
| --- | --- |
| W A S D or arrows | D-pad |
| Space or K | 2 |
| J | 1 |
| L | 1 and 2 |
| F or I | A |
| U | B |
| R | Shake |
| Left mouse button | Point |
| Enter or Backspace | + (the game's menu) |
| Esc | Options |
| F11 | Full screen |

</details>

## Graphics

- **Too slow?** Use **Graphics > Find the best settings**, or choose a lower resolution.
- **More than 60 fps:** choose it under **Graphics > Frame rate**. The game itself keeps its speed.
  - **Native** draws every picture. It looks best and needs the most power.
  - **Interpolated** calculates the pictures in between. It needs less power and adds about one picture of delay.
  - **Lossless Scaling** does this with `Lossless.dll` from your own copy of [Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/).

## Known problems

- **Raspberry Pi 4:** the game does not always hold 60 fps at 720p and above.
- **Shield TV Pro:** the picture sometimes stops for a moment, and the sound can drop out briefly.

## Help

[Open an issue](https://github.com/SomeComputerGuy/SuperPaperFlip/issues) with your device, the version and what you did. Please don't attach game files.

## Thanks

SuperPaperFlip starts from the code of [Paint Splash](https://github.com/SomeComputerGuy/paintsplash). Thank you to everyone whose work it builds on:

<details>
<summary>Projects and licenses</summary>

**Code**
- [Paint Splash](https://github.com/SomeComputerGuy/paintsplash), [ZeldaWWHDRecomp](https://github.com/ZeldaWWHDRecomp/ZeldaWWHDRecomp), [its Android port](https://github.com/GreenNaugahyde/ZeldaWWHDRecompAndroid), [WindWakerHD-Android-Plus](https://github.com/Nycolazs/WindWakerHD-Android-Plus) and [Cemu](https://github.com/cemu-project/Cemu) (MPL-2.0)
- [Dolphin](https://github.com/dolphin-emu/dolphin) and [potrace](https://potrace.sourceforge.net/) (GPL-2.0-or-later)
- [The Conduit Recomp](https://github.com/VictorMarcinschi/the-conduit-recomp), [aurora](https://github.com/encounter/aurora), [noclip.website](https://github.com/magcius/noclip.website), [Paper Cut](https://github.com/LLCOOLT/paper-cut) and [Mesa](https://www.mesa3d.org/) (MIT)
- [nod](https://github.com/encounter/nod) (MIT or Apache-2.0)
- [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) and [ncnn](https://github.com/Tencent/ncnn) (BSD-3-Clause)
- [Rounded M+](https://fonts.google.com/specimen/M+PLUS+Rounded+1c) (SIL Open Font License 1.1)

**Other Super Paper Mario projects we learned from**
- [NewSuperPaperBros](https://github.com/josiahg2502-glitch/NewSuperPaperBros) by josiahg2502-glitch, with [its Android port](https://github.com/kasugaAyumu67/New-Super-Paper-Bros-Android-Port) by kasugaAyumu67 and [spm-nx](https://github.com/Eladerino/spm-nx) by Eladerino
- [OpenSPM](https://github.com/Mooshi3/openspm) by Mooshi3
- [spm-decomp](https://github.com/SeekyCt/spm-decomp), [spm-headers](https://github.com/SeekyCt/spm-headers) and [spm-docs](https://github.com/SeekyCt/spm-docs) by SeekyCt, and [spm-us0](https://github.com/floow5060/spm-us0) by floow5060
- [Level Editor/Randomizer](https://github.com/skawo/Super-Paper-Mario-Level-Editor-Randomizer) by skawo
- [Super-Paper-Mario-Patch](https://github.com/Wii-Patches/Super-Paper-Mario-Patch) by Wii-Patches

**Libraries**
- [Zstandard](https://github.com/facebook/zstd), [GamepadMotionHelpers](https://github.com/JibbSmart/GamepadMotionHelpers), [SMAA](https://github.com/iryoku/smaa), [FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR), glslang, SPIRV-Tools, SPIRV-Headers, Vulkan Memory Allocator, volk, libarchive, XZ Utils, bzip2, stb_truetype, Basis Universal, LLVM, libadrenotools, SDL, MoltenVK, cereal and [gamescope](https://github.com/ValveSoftware/gamescope)

The full license texts are in the app under **About and licenses**.

</details>

## License

[GNU General Public License](LICENSE), version 3 or any later version. Files that say MPL-2.0, and files from Paint Splash without a notice of their own, can also be used under the [Mozilla Public License 2.0](licenses/LICENSE-MPL-2.0.txt).
