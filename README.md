# Rood Double

**0.1.5 · Beta**

## Description

This project is a Thor targeted Android port of https://github.com/JEschete/VS-NativePort. It might work on other dual screen handhelds, but it was tested on a Thor Pro. This is absolutely not designed to be a faithful 1-1 port of the PS1 game, and I mostly made it to mess about and add features that I wanted.

Additional features:
- Second screen functionality built in, moving Ashley's stats off the main game window, and giving you useful information about enemy targets
- Dim feature will dim the second screen 5 seconds after you leave the Target tab, Ashley takes damage, or you touch the bottom screen. Doing any of these things again will bring the brightness back
- Modern camera control - full orbiting camera control with the right analog stick. Hold L1 and Up/down on the right analog to zoom in and out, press Select to return the camera to its normal position, click the right analog stick to switch to a follow camera. Please note that the game sometimes fails to save if the camera is zoomed out or in an odd position, reset the position and try again if you get Save Failed.
- Increased inventory - You have lots more equipment slots to work with. IMPORTANT - This means this port is NOT compatible with PS1 or emulator saves, and vice versa.
- Combat Equipment swap - you can use the Change Equipment option in the Target tab while targeting an enemy to swap to a more suitable weapon or other equipment without unpausing the game. The menu will highlight weapons that are recommended for dealing with the target.
- 16:9 Widescreen - Uses the full aspect ratio of the Thor. There are still some minor graphical glitches this causes that I'm trying to nail down. Nothing game breaking so far.
- Launcher options - increase drop rates or guarantee drops, enable a chance for enemy drops to be upgraded in tier or quality, save anywhere, workshop anywhere, always increase weapon affinity, easier chains. Turn em off if you don't want em.

This was made with heavy use of AI because I am a full idiot, it has not been tested for a full playthrough, there can and likely will still be bugs, issues etc. Report anything you find and I'll fix what I can, or fork it and go nuts.

I have not tested this on a single screen Android device and I probably won't.

## Install and import game data

Download `Rood-Double-0.1.5.apk` from the GitHub Releases page and install it on
your AYN Thor. Enable the lower screen and open Rood Double from the upper
screen. Bring your own US copy of Vagrant Story (`SLUS-01040`) and choose one of
the import methods below. The **Play** button becomes available when the
import finishes.

### Import a prepared ZIP

1. Extract your disc with the PC client's asset extractor.
2. ZIP the contents of the extracted asset folder. Keep `files.tsv`,
   `disc/`, and `audio/` together at the ZIP root or directly inside one
   `assets/` folder. Keep the original subdirectories, including
   `disc/BATTLE/BATTLE.PRG` and the converted intro
   `disc/MOV/TITLE.STR.mkv`.
3. Copy the ZIP to the Thor, select **Import ZIP** in Rood Double, and pick
   the archive. When the launcher shows **Extracted assets ready**, select
   **Play**.

### Import a BIN/CUE pair

1. Copy your unmodified US `SLUS-01040` `.bin` and `.cue` to the Thor.
   The CUE must describe one `MODE2/2352` track with
   `INDEX 01 00:00:00`.
2. Select **Import BIN/CUE**. Pick the `.cue` first, then the `.bin` named
   in the CUE.
3. Wait while Rood Double verifies the disc and prepares its files, music,
   sound effects, streamed audio, and intro movie on the device. When the
   launcher shows **Extracted assets ready**, select **Play**.

Saves are stored in the app's private `files/saves/` directory. Back up your
saves before uninstalling the app.

## Launcher options

| Option | What it does |
| --- | --- |
| Widescreen 3D | Expands the top-screen 3D view to 16:9 and keeps the menus and 2D HUD in their original positions. Turn it off for a pillarboxed 4:3 view. |
| Enemy loot chance | Multiplies the original drop chance by 1×, 1.5×, 2×, 3×, 5×, or 10×, capped at 100%. |
| Always drop loot | Guarantees each enemy loot roll that has a nonzero base chance. This setting overrides the loot multiplier. |
| Save anywhere | Enables the in-game Save command away from save points. |
| Workshop anywhere | Enables the in-game Workshop command away from workshops and gives it access to all material types. |
| Guaranteed weapon class growth | Guarantees an increase in the matching enemy Class rating when Ashley lands an eligible hit with his weapon and the rating has room to grow. |
| Easier Chains | Doubles the input window for chain attacks. Off by default, which uses the original timing. |
| Lucky drops | Gives eligible equipment drops a chance to rise one or two tiers when a higher tier exists, with a separate chance to become Damascus. |
| Combo Helper | Shows inventory recipes for tier and material upgrades on the lower screen in the Combine menus. On by default. |
| Snowfly Guide | Marks the next exit through Snowfly Forest with a green dot on the minimap. Off by default. |

## Lower screen

- **Ashley** shows HP, MP, Risk, buffs and debuffs, and the body damage map.
  Turn on **Dim** to dim this tab five seconds after targeting ends, taking
  damage, or touching the panel. Touching the panel, taking damage, or opening
  the Target tab restores standard brightness.
- **Target** shows the highlighted enemy and limb, the enemy's HP, MP, Class,
  and weaknesses, and Ashley's Risk. Press **R1** in the attack targeting
  sphere or tap **Change Gear** on the Target tab to switch gear while combat is paused.
  Move with the D-pad or left stick, press **A** to confirm, and press **B**
  to go back or close Change Gear.
- **Combo Helper** opens while combining blades, shields, or armor. It lists
  upgrades using items you own and marks recipes that require another workshop.
  Leaving the Combine menu returns to **Ashley** and restores **Dim** if enabled.

## Build from source

The Windows build uses Android SDK Platform 35, Build Tools 35.0.1, NDK
29.0.14206865, JDK 17, Visual Studio's C++ tools with CMake and Ninja, Git
for Windows, and Python 3.10 or newer. Run `Native/Android/Build.ps1` from the
source root and pass your local tool paths.

```powershell
.\Native\Android\Build.ps1 -Sdk $sdk -Jdk $jdk -Downloads $downloads -CmakeRoot $cmakeRoot -GitBash $gitBash
```

`-CmakeRoot` points to the Visual Studio directory containing
`CMake/bin/cmake.exe` and `Ninja/ninja.exe`. `-Downloads` points to a dependency
cache containing these files and the Meson script.

```text
libsdl-org-SDL-release-3.4.16.tar.gz
nlohmann-json-v3.12.0.tar.gz
sfizz-1.2.3.tar.gz
webmproject-libwebm-libwebm-1.0.0.32.tar.gz
videolan-dav1d-1.5.4.tar.gz
tools/meson-1.9.0-633807/meson.py
```

Use a complete sfizz source archive with its submodules included. The
build downloads and verifies the remaining media and HD UI dependencies.
It writes a debug-signed APK to `build/rood-android/Rood-Double-debug.apk`.
Pass `-NativeOnly` to build only the native game library. The 0.1.5 beta APK
also uses debug signing.

## Credits

This project further builds on the work done by:

1. https://github.com/JEschete/VS-NativePort - Rood Double is an Android port of this project and would not exist without it. The author of this project also credits:
1. https://github.com/ser-pounce/rood-reverse - the foundational Vagrant Story decompilation project.
1. https://github.com/noprompt/rood-reverse - additional decompilation and verified-function work.
1. https://github.com/noprompt/rood-boi - native-port implementation references

The Android build uses diodiogod's Vagrant Story HD Fonts + UI Art for the
US release. [Vagrant Story HD Fonts + UI Art v0.11 beta](https://github.com/diodiogod/vagrant-story-hd-dialogue-font/releases/tag/v0.11-beta)

## License

Original project contributions use CC0 1.0 Universal where indicated.
Upstream components retain their respective licenses. The beta release
provides the FFmpeg and libaom source archives alongside the APK.
[Project license](LICENSE) · [Third-party notices](THIRD_PARTY.md)
