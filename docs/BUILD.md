[Back to SuperPaperFlip](../README.md)

# Building SuperPaperFlip

You build the Android and Linux versions on Linux, the Windows version on Windows and the Mac version on a Mac. No build contains game code.

The releases are built on GitHub by the [workflow files](../.github/workflows), which also list the packages each system needs. `release.yml` builds the two APKs and, through `linux.yml` and `windows.yml`, the Linux and Windows packages; `macos.yml` adds the two Mac packages when they are ready, or later when it is run by hand with the name of the release. `android.yml` builds for every push, `linux.yml` and `windows.yml` for every push that changes more than the README and these pages.

Every build needs Rust 1.101.0 from [rustup](https://rustup.rs) for nod, the library that reads disc images: `rustup default 1.101.0`. The sections below name what to add to it.

## Android, on Linux

You need JDK 27 and the Android SDK with platform 37.2, build tools 37.0.0, CMake 4.4.5 and NDK 30.0.16248370, and Rust's library for Android: `rustup target add aarch64-linux-android` (for x86_64 devices `x86_64-linux-android`).

```sh
# LLVM 23.1.8 for the on-device recompiler, into build/llvm/install
bash tools/android/build-llvm.sh

# the bundled Turnip driver, into ~/.cache/superpaperflip-turnip/out
bash tools/android/build-turnip.sh

# the APK
cd android
./gradlew -PsuperpaperflipPublicRelease=true :app:assembleRelease
```

Both scripts look for the NDK in `~/Android/Sdk/ndk/`; set `ANDROID_NDK` to point them elsewhere. Signing needs a key: set `SUPERPAPERFLIP_KEYSTORE`, `SUPERPAPERFLIP_KEYSTORE_PASSWORD` and `SUPERPAPERFLIP_KEY_ALIAS`, or write `android/keystore.properties`. The APK is written to `android/app/build/outputs/apk/release/`.

For a device with an x86_64 processor, run `ANDROID_ABI=x86_64 bash tools/android/build-llvm.sh` and add `-PsuperpaperflipAbi=x86_64` to the Gradle command. That APK has no Turnip driver.

## Linux

On Ubuntu 22.04 or newer, on the processor you build for. You need clang and clang++ with lld of the same version (the releases use clang 23 on ARM and the NDK's clang on x86_64), CMake, Ninja, pkg-config, `glslc` (the Android NDK has one for x86_64; `tools/linux/build-glslc.sh` builds it into `build/glslc-linux`) and the development packages listed in [`linux.yml`](../.github/workflows/linux.yml).

```sh
export CC=clang CXX=clang++
bash tools/linux/build-llvm.sh        # LLVM 23.1.8, into build/llvm-linux/install
cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_EXE_LINKER_FLAGS=-static-libstdc++ -DGLSLC=/path/to/glslc
ninja -C build/linux superpaperflip
tools/linux/package.sh build/linux out VERSION
tools/linux/flatpak.sh out VERSION
```

The program is `build/linux/superpaperflip`; `ninja -C build/linux recomp_test` builds a test of the recompiler with a small program of its own, `loader_test` one of the disc reader and the program loader, `system_test` one of the console below the game, `gx_test` one of the reader of the graphics commands, `gx_picture_test` one of the pictures that the renderer draws, for which a software Vulkan driver is enough, `best_test` one of the search for the best settings with made-up devices, `redraw_test` one of the redrawing of the game's pictures. All but `gx_test`, `gx_picture_test`, `menu_test` and `best_test` take a new folder as their argument; `gx_picture_test` takes the form of the depth, `24`, `24s` or `float`. `gx_replay` plays a recording of those commands through the renderer, without a window, and with `--device` lists what the graphics driver can do; the Android build has it too, for `adb shell`. `package.sh` makes the AppImage and the `.tar.gz` in `out`, and `flatpak.sh` puts the program from the `.tar.gz` into a Flatpak, with gamescope's Vulkan layer for the Steam Deck's Game Mode, which it builds from its source.

## Windows

In an MSYS2 shell on Windows, with CMake, Ninja, Python, ImageMagick and `glslc`. The compiler is llvm-mingw; `get-tools.sh` downloads it. Rust has to use it too: `rustup default 1.101.0-x86_64-pc-windows-gnullvm` (on ARM `aarch64`).

```sh
bash tools/windows/get-tools.sh build/llvm-mingw
ROOT=$(cygpath -m "$PWD")
export LLVM_MINGW=$ROOT/build/llvm-mingw PATH=$PWD/build/llvm-mingw/bin:$PATH
bash tools/windows/build-llvm.sh      # into build/llvm-windows/install
cmake -S . -B build/windows -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=$ROOT/cmake/mingw.cmake -DGLSLC=C:/path/to/glslc.exe
ninja -C build/windows superpaperflip
bash tools/windows/package.sh build/windows out VERSION
```

For an ARM processor, set `WINDOWS_ARCH=aarch64` first and build on a Windows PC with an ARM processor; `tools/windows/build-glslc.sh` builds `glslc` there.

## Mac

On a Mac with Apple silicon or an Intel processor, with Xcode's compiler, CMake, Ninja, `glslc` and clang 23 from Homebrew (`llvm`, or `llvm@23` once `llvm` is newer).

```sh
export MACOSX_DEPLOYMENT_TARGET=13.3
LLVM_BUILD_DIR=$PWD/build/llvm-macos bash tools/linux/build-llvm.sh
cmake -S . -B build/macos -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DGLSLC=/path/to/glslc
ninja -C build/macos superpaperflip
tools/macos/package.sh build/macos out VERSION
```

The program is for the kind of processor of the Mac that builds it.
