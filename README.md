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

All artwork in this repository, including the app icon, was made for this project. The app redraws the game's pictures on your device from your own copy. Some shapes are still written down as coordinates in `runtime/src/redraw`: the pictures of buttons, which show the marks of your own controller; the outline and the glare of the Pure Hearts; the cardboard edge of the logo; the lines along which three heads are cut out for their icons; a few spots that are repaired in drawings of Bowser; and the basic forms, such as letters, a check mark and a cross, from which the app starts when it measures a picture.

## Installation

<details>
<summary><b>1. Prepare your game files</b></summary>

- **Your own disc:** you need a disc image that you made from it. [This guide shows how](https://wii.hacks.guide/dump-games.html).
- **Format:** the disc image is read directly, so you don't have to unpack it.
- **Supported releases:** all eight Wii discs work.
- **On a TV:** put the file on a USB drive.

<details>
<summary>Check your copy</summary>

| Release | Versions |
| --- | --- |
| USA | Rev 0, Rev 1, Rev 2 |
| Europe | Rev 0, Rev 1 |
| Japan | Rev 0, Rev 1 |
| Korea | the only one |

- **Disc images:** RVZ, WBFS, ISO, WIA, CISO, GCZ and NFS
- **Archives:** a disc image inside a zip, RAR, 7z or tar file, or packed with gzip, bzip2, xz or zstd

</details>

</details>

<details>
<summary><b>2. Get the app for your device</b></summary>

Download it from the [releases page](https://github.com/SomeComputerGuy/SuperPaperFlip/releases). The file name tells you which one is yours:

| Your device | Look for |
| --- | --- |
| Android phone, handheld or TV box | `arm64-v8a` .apk |
| Android with an Intel or AMD processor | `x86_64` .apk |
| Windows PC | `windows-x86_64` .zip |
| Windows 11 PC with an ARM processor | `windows-aarch64` .zip |
| Linux PC | `linux-x86_64` .AppImage or .flatpak |
| Steam Deck | `linux-x86_64` .flatpak |
| Linux on a 64-bit ARM processor | `linux-aarch64` .AppImage or .flatpak |
| Mac with Apple silicon | `macos-arm64` .zip |
| Mac with an Intel processor | `macos-x86_64` .zip |

The Mac files take longer to build and are added to a release later.

At its first start, SuperPaperFlip asks whether it may look for new versions on that page. If you say yes, it looks at every start, and always asks before it installs one.

The packages for Windows, Linux and Mac are ready for [RecompLauncher](https://github.com/elripalda/RecompLauncher), but SuperPaperFlip is not in its list of games yet. Setting the game up and starting it from there is only tried on Linux.

Use Obtainium? The **Add to Obtainium** button at the top of this page adds SuperPaperFlip to it, with test versions included.

| System | Needs |
| --- | --- |
| **Android** | Android 11 or newer, 64-bit ARM or x86-64 |
| **Windows** | x86-64 or 64-bit ARM |
| **Linux** | Ubuntu 22.04, or another system of that age or newer; x86-64 or 64-bit ARM |
| **Mac** | macOS 13.3 or newer; Apple silicon or Intel |

Every device also needs a graphics driver with Vulkan 1.1.

**Linux:** both versions also come as .tar.gz. Unpack it and start `superpaperflip`.

You can also [build it yourself](docs/BUILD.md).

<details>
<summary>Devices it has been played on</summary>

**Runs in our tests:**
- **NVIDIA Shield TV Pro** (2019): the opening, Flipside and the first levels have been played
- **AYN Thor:** the first levels have been played
- **Linux PC:** most of our tests are done here
- **Raspberry Pi 4** and **Orange Pi 5** (Linux): the first level

**The game was not tried yet on:**
- Other Android phones and handhelds
- Windows and Mac: only the start of the program is tested

</details>

</details>

<details>
<summary><b>3. Start it</b></summary>

- **Android:** install the APK and open it.
  - **On a TV:** sideload the APK, for example with `adb install`.
  - **TV controls:** you need a controller to play. The remote only works in the menus.
  - **TV game mode (ALLM):** the app asks the TV to switch to its game mode, so that your button presses show up sooner. This works if your TV and your device support it (new, not tried yet).
- **Windows:** unpack the whole folder and start `SuperPaperFlip.exe`.
  - If a blue warning pops up, choose **More info**, then **Run anyway**.
- **Linux:** make the AppImage executable and start it.
  - **Flatpak:** open the .flatpak file with your software center and install it, or run `flatpak install --user` with the file name. Then start SuperPaperFlip from the app menu. The first installation also downloads the runtime it needs from Flathub.
  - The Flatpak may read your home folder, your cards and drives, and network drives that your system has connected in your home folder or under `/run/media`, `/media` or `/mnt`, and write only to `Documents/SuperPaperFlip` there. For anything else, choose the file with the button instead of dropping it on the window.
- **Steam Deck:** not yet tried on a real one.
  - Switch to **Desktop Mode** and download the .flatpak file.
  - Double-click it and choose **Install** in Discover.
  - Right-click SuperPaperFlip in the app menu and choose **Add to Steam**.
  - Go back to **Game Mode**. You find it in your library under **Non-Steam**.
  - Start it there. It looks for your game by itself, or you pick it with the controller, from the internal storage or a microSD card that the Steam Deck has formatted. Then let it get ready.
- **Mac:** unpack it and open `SuperPaperFlip`.
  - macOS blocks it the first time, because the app is not notarized by Apple. Click **Done**.
  - Then open **System Settings > Privacy & Security** and click **Open Anyway**.

</details>

<details>
<summary><b>4. Pick your game and play</b></summary>

- **Pick the file:** choose your disc image. On a computer you can also drop it on the window.
- **Network drive:** on a computer, a game that you choose in the app, or drop on its window, is copied to the computer once if it's on a network drive. After that, the drive isn't needed.
  - The Flatpak only copies from drives it can see (see step 3). A game on any other drive is played from there.
  - A game that SuperPaperFlip is started with, by a shortcut or a launcher, is played from where it is.
- **First-time setup:** the app prepares the game for your device.
  - On the Shield TV Pro this took between 12 and 22 minutes in our tests.
  - You can stop it and go on later.
- **Sharper pictures:** then the app redraws the game's pictures for large screens. You can play at any time and let it go on later.
  - On the Shield TV Pro this took 21 minutes. It needs about 2 GB of storage.

</details>

<details>
<summary><b>Where your files are, and playing from a USB drive</b></summary>

**Default folders** (your save files are in `save`, save states in `states`):

- **Android:** `Android/data/io.github.somecomputerguy.superpaperflip/files`
- **Windows:** `%LOCALAPPDATA%\SuperPaperFlip\data`
- **Linux:** `~/.local/share/superpaperflip`, or under `XDG_DATA_HOME` if you set it
  - **Flatpak:** `~/.var/app/io.github.somecomputerguy.superpaperflip/data/superpaperflip`. It does not see what the AppImage has saved: use **Back up** in the one and **Restore** in the other.
- **Mac:** `~/Library/Application Support/SuperPaperFlip`

**Playing from a USB drive** (Windows, Linux and Mac):
- Make an empty folder called `portable` next to the program.
- Everything is kept in there from then on (what you already have isn't moved for you).
- When you download a new version yourself, move the folder next to the new program.
- Not possible with the Flatpak.
- **Mac tip:** if macOS ignores it, move `SuperPaperFlip.app` on its own to another folder in Finder, put `portable` next to it and start it again. Do this after every version that you download yourself, too.

</details>

<details>
<summary><b>Updating, and keeping your save safe</b></summary>

1. Save in the game.
2. Copy the whole `save` folder somewhere safe. The list above says where it is.
   - **Android phone or handheld:** connect it to a computer to reach the folder.
   - **Android TV:** open the options, choose the **?** at the top right and **Share game logs**. Turn on **Include save files** and save the .zip to a USB drive. The `save` folder is in it. Or copy the folder with `adb pull /sdcard/Android/data/io.github.somecomputerguy.superpaperflip/files/save`.
3. Install the new version over the old one. On a computer, just start the new one.
   - **Flatpak:** SuperPaperFlip tells you about a new version and opens the download page. Install the new file like the first one.

**After updating:**
- Your game, your saves and your settings are still there.
- If the new version changes how the game is translated, the first start prepares it again. This can take as long as the first time.
- Pictures that a new version draws better are redrawn. You can play meanwhile and let it go on later.
- Save states from an older version may not load, so save in the game, too.
- **To put a save back:** close the game and replace the whole `save` folder with your copy, with the folder inside it (`R8PE`, for example). On an Android TV: `adb push save /sdcard/Android/data/io.github.somecomputerguy.superpaperflip/files/`
- Android won't let you go back to an older version without uninstalling, and that can delete your save.

</details>

> [!WARNING]
> **Careful on Android:** uninstalling the app deletes your save too, unless you tell Android to keep the data.

## Displays

<details>
<summary><b>One screen, like on a phone or a TV</b></summary>

- The whole game on one screen in 16:9, as on the Wii.

</details>

<details>
<summary><b>Computer</b></summary>

- The game starts in one window.
- Press **F11** for full screen.

</details>

<details>
<summary><b>Two screens, like on the AYN Thor</b></summary>

- The game is on the top screen. The lower one shows a map of the level and the HUD.

</details>

## Features

**In the newest version**

- **The game:** all eight discs run from a new save file to Flipside, the town where the adventure starts
- **Controls:** play with a controller, by touch, or with keyboard and mouse
- **Options:** a menu in the game for the resolution, the volume, the language and the buttons, which you can change
- **Save states:** save and load at any moment in five slots, have one made at intervals, and go on right where you left off
- **Button pictures:** the texts and the title screen show the buttons of your Nintendo, Xbox, PlayStation or NVIDIA controller, or those you choose
- **Pointer:** point with the right stick, a finger, the mouse or by moving the device
- **Languages:** every language of your release (the European one has English, French, German, Spanish and Italian)
- **Resolution:** sharper than on the Wii, depending on your display
- **Edges and enlarging:** SMAA for smooth edges, FSR 1 where the picture is smaller than your display; both off from the start
- **Your own look:** colors, sharpness, paper shadows, and the lines of an old television; all off from the start
- **Frame rate:** 60 fps, also with a European disc; 120, 180 or 240 fps on a display that can show it, drawn by the game itself or with pictures calculated in between, by the app or by Lossless Scaling, if you have it (new, not tried on a display above 60 Hz yet)
- **Your disc image:** read directly, in all common formats; a changed copy of the game can be loaded anyway, after a warning
- **Quick start:** straight to your save files, without the safety screens
- **Mods and cheats:** unlimited HP, free shops and many more, instant text, and a new game without the story at the beginning
- **Saves:** backups in one file, the last ten saves to go back to (with level and play time), and saves from Dolphin or a Wii (new, still being tested)
- **Two screens:** a map and the HUD on the lower one (new, still being tested)
- **Rumble:** on controllers that have it, with a setting for its strength (new, not tried yet)
- **Adreno drivers:** the Turnip graphics driver is built in; you can also use the one of your device or install another

See the [full list](docs/FEATURES.md) for every feature.

## Good to know

This is the current button layout. It may still change.

<details>
<summary><b>Controller</b></summary>

| Nintendo controller | On the Wii Remote | Does |
| --- | --- | --- |
| Left stick or D-pad | D-pad | Move |
| A | 2 | Jump, "yes" |
| B | 1 | Use your Pixl, "no" |
| X or R | A | Flip between 2D and 3D |
| Y | 1 and 2 together | Quick menu |
| ZL or ZR | Shake | Shake |
| L | Point | Only without a right stick: pointer on or off, the left stick or the D-pad moves it |
| Right stick | Point | Move the pointer; it stays for 2 seconds |
| + | | The options, where every button can be changed. The game stands still meanwhile |
| − | + | The game's menu |
| Home | | Opens the options, and closes them on computers |

**Xbox and PlayStation:** A is the button with the A on it. On PlayStation it is Cross.

| Wii Remote | Xbox | PlayStation |
| --- | --- | --- |
| 2 | A | Cross |
| 1 | B | Circle |
| 1 and 2 together | Y | Triangle |
| A | X or RB | Square or R1 |
| Shake | LT or RT | L2 or R2 |
| + (the game's menu) | Select | Create or Select |
| The options | Start | Options or Start |
| Point | Right stick | Right stick |

- **Scenes run faster** while you hold the button that flips. Nothing is left out, and a question waits for your answer.
- **Text runs on** while you hold 1 and 2 together.
- A new controller is greeted with a guide: choose whether the letters or the places of its buttons count, and try every button.
- On computers, a controller that does nothing can be taught: under **Controls**, **Controller**, choose **Controller that is not recognized** and press its buttons one after another.
- **Controls** in the options also has the dead zones of the sticks, the strength of the rumble, holding a button instead of tapping it, and shortcuts for save states, sound, the next character or Pixl without the Quick Menu, and more.

</details>

<details>
<summary><b>Touch</b></summary>

- The buttons on the screen have the names of the Wii Remote's. A finger beside them points at the picture.
- **Flexible style:** a stick appears where your thumb lands on the left half of the screen.
- **Edit on-screen layout:** move each button, make it larger or smaller, hide it, or make it more see-through.
- **Face down = pause**, in the **Game** options: lay the device on its face, and the game stands still.

These are new and have not been tried on a device yet.

</details>

<details>
<summary><b>Keyboard and mouse</b></summary>

| Key | On the Wii Remote |
| --- | --- |
| W A S D or arrows | D-pad |
| Space or K | 2 |
| J | 1 |
| L | 1 and 2 together |
| F or I | A |
| U | B |
| R | Shake |
| Q | Pointer on or off, the D-pad keys move it |
| Enter or Backspace | + (the game's menu) |
| Esc | The options |
| F11 or Alt+Enter | Full screen |

- Every key can be changed, also to a mouse button or the wheel: **Controls** in the options.
- Hold the left mouse button to point.
- Letters are for a US keyboard. On other keyboards, the keys in the same places work.

</details>

<details>
<summary><b>Mods and cheats</b></summary>

**Game changes** (**Mods** in the options)

*While playing*

- **Walk freely in 3D:** the left stick moves you in every direction, not only in eight
- **Enemy HP bars:** a bar under each enemy shows how much HP it has left
- **HUD slides away:** the bar with HP, points and coins leaves the screen while nothing in it changes
- **No low HP warning:** the warning sound stays off
- **Sounds as text:** doors, enemies, explosions and warnings appear as text, with the side they come from

*Speech*

- **Instant text** (off from the start): speech bubbles show all their text at once
- **“Cancel” answers No** (off from the start): in questions with Yes and No, the button for “Cancel” chooses No; on the Wii it does nothing there
- **Hold a button to keep speech going** (off from the start): while you hold the button that jumps, speech goes on page after page until a question comes

*Starting the game*

- **Skip the opening fade** (on from the start): the safety screens at the start are left out
- **Intro Skip** (off from the start): a new game starts in Flipside, without the story at the beginning

*Picture*

- **Redrawn pictures** (on from the start): the game's pictures, redrawn for today's screens

**Challenges** (**Mods > Challenges**)

- **Harder game:** you lose twice the HP, and defeated enemies give half the points
- **Other enemies:** in the levels, every room has other enemies than usual, different at each visit; bosses stay

**Cheats** (**Mods > Cheats**, off from the start)

Switch them on and off while you play. Back up your save first.

- **One-hit wins:** any hit that does damage defeats a normal enemy. Bosses fight as usual.
- **Enemies can't hurt you**
- **Always stylish:** every jump on an enemy ends in a stylish move, without shaking
- **More points:** defeated enemies give 2, 5 or 10 times the points
- **Unlimited HP**
- **Full healing:** everything that heals fills all your HP
- **No bad effects:** poison, slowness, reversed controls and the like
- **Never use up items**
- **Missed items come back:** an attack item that finds no enemy goes back into the bag
- **Free shops:** items, cards and maps in shops cost 0 coins, and so does the machine for Choco-bars
- **999 coins**
- **More coins:** each one counts 2, 5 or 10 times
- **9999 arcade tokens**
- **Unlimited flip:** stay in 3D as long as you like
- **Move faster:** 1.5 or 2 times as fast
- **Moon jump:** hold the jump button to keep rising
- **No countdown** in the Pit of 100 Trials
- **Pit key from the last enemy:** in the Pit of 100 Trials, the last enemy of each floor has the key
- **No darkness in 7-2**
- **Once, at the press of a button:** all cards, all treasure maps, highest attack and HP, all characters, all Pixls
- **Give me an item:** a list of all items, by their names in the game; choose one and it is in your bag

</details>

<details>
<summary><b>Frame rate and graphics</b></summary>

- The game runs at 60 fps, as on the Wii, also with a European disc.
- **120, 180 or 240 fps:** under **Graphics > Frame rate**, in three ways. All are new; no display above 60 Hz has been tried yet.
  - The list has what your display can show: 120 fps from about 120 Hz on, 240 fps from about 240 Hz on. 180 fps is there only where every picture stands equally long, for example at 180 or 360 Hz.
  - On displays with 144 or 165 Hz, 120 fps are slightly uneven: some pictures stand longer than others.
  - The game itself always runs 60 times a second, as on the Wii. It gets no faster, and the buttons do not react faster either.
- **Native:** every picture is drawn completely. In those between two steps of the game, everything that moves, and the view, is drawn a part of its way further.
  - It looks the cleanest, but your device draws two, three or four times as much. What it cannot keep up with makes the game slower.
  - What you see 60 times a second comes at the same time as at 60 fps. So there is no further delay, and no shorter one.
  - Fades, colors, sliding textures and quick turns still change 60 times a second.
  - The further pictures leave nothing in the game: each is drawn while the game waits for the TV, and then the game's whole memory and its clock are put back as they were. So the game does the same at every rate, in the same order and at the same moment.
  - Checked on a Raspberry Pi 4, without a display: about 30 scenes of the American game, from all eight chapters, each about 15 to 30 seconds long, at 120, 180 or 240 fps against the same at 60 fps. Among them are towns, a shop, menus, turning the world, fights, items with their action commands and rooms of bosses. The game's whole memory, looked at six times a second, its sound and the moment of everything that it did were equal to the last bit.
  - Not checked: long play, most rooms, most of the small games and how it looks on a display. Of the other seven versions, only the start and one scene each.
  - Where the game itself takes more than two sixtieths of a second for one picture, those in between are left out for a moment.
  - A changed copy of the game may keep 60 fps only, if it was changed in a place that this needs.
- **Interpolated:** the app calculates the pictures in between. It needs no other file.
  - On a Raspberry Pi 4 at 480p and 720p, the first picture in between took 35 to 60 % of the graphics chip's time for one of the game, and each further one 15 to 35 %. On an NVIDIA Shield, in the town Flipside with the game drawn as large as the display, it was 60 and 40 % at 1080p, 36 and 30 % at 4K. A smaller picture that is enlarged to the display costs more, for every picture shown. Other devices are not measured yet.
  - It adds about one picture of delay. When the room changes or the view switches between 2D and 3D, the game's own picture stays for a moment longer instead.
- **Lossless Scaling:** calculates such pictures in another way.
  - It needs `Lossless.dll` from your own copy of [Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/) (tested with 3.2.2). The app does not contain it.
  - Copy the file to your device and choose it under **Graphics > Frame generation**, then choose the **Frame rate** above.
  - It adds about one picture of delay and takes a part of the graphics chip.
- **Both together:** on a display with 240 Hz, 240 fps are also there as 120 drawn pictures and one calculated after each.
- **Resolution:** under **Graphics > Resolution** in the options. **Automatic** fits your screen, on a TV with Android up to 1440p, on an NVIDIA Shield TV Pro (2019) up to 4K.
- **Too slow?** Choose a lower resolution there, or let the game measure what your device can hold: stand in a busy place, then **Graphics > Find the best settings** (about a minute).
- **Enlarging:** on the same page as the resolution, how a picture smaller than your display is made larger.
- **Edge smoothing, paper shadows, old television:** under **Graphics > Picture quality**. Each takes some of the graphics chip.
- **Colors and sharpness:** on their own page under **Graphics**, with a filter for color-blind players. Counters, texts and menus stay as they are.

**Already set up for you**

| Device | Resolution |
| --- | --- |
| **Raspberry Pi 4** (Linux) | 480p, with the game's own pictures |
| **Orange Pi 5** (Linux) | 1440p |
| **NVIDIA Shield TV Pro (2019)** | 4K |

</details>

## Known problems

- **Raspberry Pi 4:** the game does not always hold 60 fps at 720p.
- **Shield TV Pro:** the picture sometimes stops for a moment, and the sound can drop out briefly.
- **Android TV:** Back on the remote closes the app without asking while the game is still starting. In the game, it opens the options.
- Nobody has played the game through to the end with it yet.

## Help

Stuck, or found a bug? [Open an issue](https://github.com/SomeComputerGuy/SuperPaperFlip/issues) and include:

- **Your device**, the **version** and **what you did**

> [!IMPORTANT]
> Please don't attach game files.

## Thanks

SuperPaperFlip starts from the code of [Paint Splash](https://github.com/SomeComputerGuy/paintsplash) and builds on ZeldaWWHDRecomp, its Android port, WindWakerHD-Android-Plus, Dolphin, The Conduit Recomp, aurora, nod, Cemu and Mesa. It also learned a lot from NewSuperPaperBros, OpenSPM, spm-decomp and other Super Paper Mario projects. Thank you!

<details>
<summary>Everything it builds on</summary>

- [Paint Splash](https://github.com/SomeComputerGuy/paintsplash) (MPL-2.0): the code this project started from.
- [ZeldaWWHDRecomp](https://github.com/ZeldaWWHDRecomp/ZeldaWWHDRecomp) (MPL-2.0): the recompiler, the runtime and the renderer started from this project.
- [GreenNaugahyde/ZeldaWWHDRecompAndroid](https://github.com/GreenNaugahyde/ZeldaWWHDRecompAndroid) (MPL-2.0): the Android port.
- [Nycolazs/WindWakerHD-Android-Plus](https://github.com/Nycolazs/WindWakerHD-Android-Plus) (MPL-2.0): several renderer and GPU driver fixes.
- [Dolphin](https://github.com/dolphin-emu/dolphin) (GPL-2.0-or-later): the sound mixer, in `runtime/src/system/sound_mixer.cpp` and `sound_weights.inc`.
- [The Conduit Recomp](https://github.com/VictorMarcinschi/the-conduit-recomp) (MIT, `licenses/LICENSE-conduit.txt`): parts of the console below the game, in `runtime/src/system`.
- [aurora](https://github.com/encounter/aurora) (MIT, `licenses/LICENSE-aurora.txt`): how the Wii Remote's library calculates, in `runtime/src/system/remote.cpp`.
- [Rounded M+](https://fonts.google.com/specimen/M+PLUS+Rounded+1c) (SIL Open Font License 1.1, `licenses/LICENSE-mplus.txt`): the kanji of the game's Japanese letters, in `runtime/src/vk/kanji.inc`.
- [noclip.website](https://github.com/magcius/noclip.website) (MIT, `licenses/LICENSE-noclip.txt`): how the game's figures are stored and move, in `runtime/src/art/figure.cpp`.
- [Paper Cut](https://github.com/LLCOOLT/paper-cut) (MIT, `runtime/third_party/paper-cut/LICENSE`): reads the game's music for the page that prepares the game.
- [nod](https://github.com/encounter/nod) (MIT or Apache-2.0, `licenses/LICENSE-nod.txt`): reads the disc images.
- [Cemu](https://github.com/cemu-project/Cemu) (MPL-2.0): `runtime/src/espresso_fp.c` and the meaning of the processor instructions follow Cemu.
- [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) (BSD-3-Clause, `licenses/LICENSE-realesrgan.txt`), run by [ncnn](https://github.com/Tencent/ncnn) (BSD-3-Clause), and [potrace](https://potrace.sourceforge.net/) (GPL-2.0-or-later): redraw the game's pictures larger on the player's device, in `runtime/src/redraw`. The idea to rebuild them as closed, filled shapes in layers is SomeComputerGuy's.
- [Mesa](https://www.mesa3d.org/) (MIT, `runtime/third_party/mesa-turnip/LICENSE`): the Turnip driver for Android, built by `tools/android/build-turnip.sh` with the patches in `tools/android/turnip/patches`.

**Other Super Paper Mario projects.** We compared our work with theirs and learned from them how the game works:
- [NewSuperPaperBros](https://github.com/josiahg2502-glitch/NewSuperPaperBros) (GPL-3.0) by josiahg2502-glitch: a recompilation of this game for Windows and Linux. Its solutions, its buttons and its players' reports showed us what matters.
- Projects that bring it to more systems: [New-Super-Paper-Bros-Android-Port](https://github.com/kasugaAyumu67/New-Super-Paper-Bros-Android-Port) by kasugaAyumu67 for Android and [spm-nx](https://github.com/Eladerino/spm-nx) (GPL-3.0) by Eladerino for the Switch.
- [OpenSPM](https://github.com/Mooshi3/openspm) (MIT) by Mooshi3: another recompilation, with very good notes on the game's files.
- [spm-decomp](https://github.com/SeekyCt/spm-decomp) (CC0), [spm-headers](https://github.com/SeekyCt/spm-headers) and [spm-docs](https://github.com/SeekyCt/spm-docs) by SeekyCt, and [spm-us0](https://github.com/floow5060/spm-us0) (CC0) by floow5060: the names and the meaning of the game's functions.
- [Super Paper Mario Level Editor/Randomizer](https://github.com/skawo/Super-Paper-Mario-Level-Editor-Randomizer) (MIT) by skawo: which enemies and rooms can be changed without harm, for "Other enemies".
- [Super-Paper-Mario-Patch](https://github.com/Wii-Patches/Super-Paper-Mario-Patch) (MIT) by Wii-Patches: Classic and GameCube controllers in the original game, a model for our buttons.

**Libraries:**
- **In `runtime/third_party/`:** [Zstandard](https://github.com/facebook/zstd) (BSD-3-Clause), [GamepadMotionHelpers](https://github.com/JibbSmart/GamepadMotionHelpers) (MIT), [SMAA](https://github.com/iryoku/smaa) (MIT) and [FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR) (MIT)
- **Downloaded by the build:** glslang, SPIRV-Tools, SPIRV-Headers, Vulkan Memory Allocator, volk, libarchive, XZ Utils, bzip2, stb_truetype, Basis Universal (Apache-2.0) and LLVM
- **Also for Android:** libadrenotools (BSD-2-Clause)
- **Also for computers:** SDL (Zlib)
- **Also for the Mac:** MoltenVK (Apache-2.0), with cereal (BSD-3-Clause, `licenses/LICENSE-cereal.txt`)
- **Also in the Flatpak:** the Vulkan layer of [gamescope](https://github.com/ValveSoftware/gamescope) (BSD-2-Clause), for the Steam Deck's Game Mode; its license texts are in the Flatpak's `licenses.txt`

The program shows the full license texts under **About and licenses**.

</details>

- **License:** [GNU General Public License](LICENSE), version 3 or any later version. Files that say MPL-2.0, and files from Paint Splash without a notice of their own, can also be used under the [Mozilla Public License 2.0](licenses/LICENSE-MPL-2.0.txt).
- **Lossless frame generation** (`runtime/src/vk/lsfg.cpp`) is our own code. The LSFG shaders that it runs are not part of this project: the app reads them from your own `Lossless.dll`.
- **Build it yourself:** [Here is how](docs/BUILD.md)
