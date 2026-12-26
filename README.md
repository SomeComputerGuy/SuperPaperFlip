<p align="center"><img src="docs/banner.jpg" alt="Super Paper Flip" width="760"></p>

# SuperPaperFlip

Super Paper Mario, from your own disc, as a native game for Android, Windows, Linux and Mac.

**Work in progress: there is nothing to download or play yet.**

## Planned

- Runs the game's own code, translated on your device
- Every release of the game: USA, Europe, Japan and Korea
- Two screens, like on the AYN Thor: the game on top, a map and the HUD below
- One screen, for phones, TVs and computers
- High resolutions and frame rates, up to 4K at 120 fps if your device can keep up
- Cheats and HD textures

## Legal

SuperPaperFlip is an unofficial fan project. It is not affiliated with, endorsed by or sponsored by Nintendo or Intelligent Systems. "Super Paper Mario", "Wii" and related names are trademarks of their owners and are used here only to say which game this software works with.

This repository contains no game code and no game assets. You need a copy of the game that you own and dumped yourself from your own disc. We do not condone piracy and will not help anyone obtain the game.

## Thanks

SuperPaperFlip starts from the code of [Paint Splash](https://github.com/SomeComputerGuy/paintsplash) (MPL-2.0), which builds on these projects. Thank you!

- [ZeldaWWHDRecomp](https://github.com/ZeldaWWHDRecomp/ZeldaWWHDRecomp) (MPL-2.0): the recompiler, the runtime and the renderer started from this project
- [GreenNaugahyde/ZeldaWWHDRecompAndroid](https://github.com/GreenNaugahyde/ZeldaWWHDRecompAndroid) (MPL-2.0): the Android port
- [Nycolazs/WindWakerHD-Android-Plus](https://github.com/Nycolazs/WindWakerHD-Android-Plus) (MPL-2.0): several renderer and GPU driver fixes
- [Cemu](https://github.com/cemu-project/Cemu) (MPL-2.0): `runtime/src/espresso_fp.c` and the meaning of the processor instructions follow Cemu
- [Mesa](https://www.mesa3d.org/) (MIT): the Turnip driver for Android, built by `tools/android/build-turnip.sh` with the patches in `tools/android/turnip/patches`
- [The Conduit Recomp](https://github.com/VictorMarcinschi/the-conduit-recomp) (MIT): parts of the console below the game, in `runtime/src/system`
- [Dolphin](https://github.com/dolphin-emu/dolphin) (GPL-2.0-or-later): the sound mixer, in `runtime/src/system/sound_mixer.cpp`
- [aurora](https://github.com/encounter/aurora) (MIT): how the Wii Remote's library calculates, in `runtime/src/system/remote.cpp`
- Libraries: [Zstandard](https://github.com/facebook/zstd), glslang, Vulkan Memory Allocator, volk, libadrenotools, libarchive, XZ Utils, [GamepadMotionHelpers](https://github.com/JibbSmart/GamepadMotionHelpers), LLVM, SDL, stb_truetype and MoltenVK

The program shows the full license texts under **About and licenses**.

## License

[GNU General Public License](LICENSE), version 3 or any later version.

Files that say MPL-2.0, and files from Paint Splash without a notice of their own, can also be used under the [Mozilla Public License 2.0](licenses/LICENSE-MPL-2.0.txt).

How to build it: [docs/BUILD.md](docs/BUILD.md)
