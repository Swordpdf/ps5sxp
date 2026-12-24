# PS5SXP

PSP games on a jailbroken PS5: a native title with a 3D shelf, the look and the buttons of PS5SX2, and Vulkan drawing through Mesa's RADV, linked in.

It is built on [PPSSPP](https://www.ppsspp.org/) 2.0.2 by Henrik Rydgard and the PPSSPP contributors, who made the emulator. PS5SXP is a separate project: please don't ask them for help with it.

![The shelf](docs/shelf.png)

| | |
|---|---|
| ![The intro](docs/intro.png) | ![Settings](docs/settings.png) |

Early work: it runs on a base PS5 (firmware 9.40), and few games have been tried. [docs/HANDOFF.md](docs/HANDOFF.md) says what was checked.

## Installing

Needs a jailbroken console with an ELF loader on port 9021. PS5SXP brings its own helper (`helper/`), which lifts it out of its sandbox at each start and ends. Without a loader, etaHEN, OnionHEN or the PS5SX2 Helper can do it, with `PPSA99403` on their jailbreak list.

1. Send `PS5SXPInstaller.elf` to the ELF loader. It downloads the latest release, checks it and puts it in `/data/homebrew/PPSA99403` (once releases are public, see below). Or copy the `PPSA99403` folder there yourself. Then install it as a homebrew title, as with PS5SX2.
2. Put games (ISO, CSO, CHD, PBP) in `/data/PS5SXP/games`, or on a USB drive in a folder named `PSP`, `games`, `ISO`, `roms` or `PS5SXP`.
3. Saves and settings are in `/data/PS5SXP/PSP`. The log of the last start is `/data/PS5SXP/boot.log`, the one before is `boot.1.log`.

The shelf shows 3D cases. Each console downloads the front, back and spine pictures itself, for the games on its shelf, from the [LaunchBox Games Database](https://gamesdb.launchbox-app.com), and keeps them in `/data/PS5SXP/covers/cache`. PS5SXP ships only a list of which picture belongs to which game, not the pictures. A game that has none gets a case drawn from its own pictures.

"Shelf shows" in the settings changes the cases to UMD discs, each with its own art inside.

**A real UMD:** connect a PSP with custom firmware by USB, with "USB device" set to "UMD Disc" in its VSH menu. The disc appears on the shelf, turning. Cross plays from it or copies it to `/data/PS5SXP/games`.

Your own pictures come first: `/data/PS5SXP/covers/ULUS10041.png` (or `.jpg`), `ULUS10041_back.png` and `ULUS10041_spine.png`. An empty file named `nodownload` in `covers` turns the downloads off.

## Buttons

| In a game | |
|---|---|
| Cross, circle, square, triangle, d-pad, left stick | the PSP's |
| L1, R1 | L, R |
| Options | Start |
| Touchpad, left half | Select |
| Touchpad, right half | Pause menu |
| R2 | Fast forward while held |

| On the shelf | |
|---|---|
| Cross, Options | Play |
| Square | The game's settings |
| Triangle | Files |
| L1, R1 | Jump five games |
| L2 | System update |
| R2 | Search. Circle shows all games again |
| Right stick, R3 | Turn the case |

In the settings: triangle puts a row back, L1 and R1 choose between this game and all games, L2 and R2 change the tab, circle goes back, and square or Options closes them. Everything is in there, in eight categories. The five color themes are under "Theme".

## Frame generation

"Frame generation" in the settings makes a frame between two of the game's. Motion looks smoother, and the picture comes a little later.

| | |
|---|---|
| FSR 3 | Built in, from [ps5-framegen](https://github.com/Swordpdf/ps5-framegen) |
| Lossless 4.0 | Needs your own `Lossless.dll`, from Lossless Scaling on Steam (file version 3.3.0.0), at `/data/PS5SXP/lossless/Lossless.dll`. PS5SXP doesn't come with it |

Games that run at 30 fps gain on any display. Games that run at 60 fps need one that takes 120 Hz. The setting's description says what it is doing at the moment. It rests in menus, with fast forward, when a game's frame rate jumps around, and when it slows the game down.

"Info box" (in "Picture") is the box in the top right corner: the frame rate, how busy the PSP's processor and the drawing are, and the resolution. "FPS graph" adds the last minute as a graph.

## Updates

L2 on the shelf looks at the latest release of this repository. Cross twice gets it: PS5SXP closes, the installer replaces its files and opens it again. Games, saves and settings are never touched, and an install that is cut off is undone the next time. A release is a tag like `sxp-0-2` with the zip that `tools/make_release.sh` makes. **Consoles can only see releases of a public repository.** While this one is private, the look says that no release is out.

## Session logs

After a game or a crash, a small logger that keeps running sends that session's report to the developers' Discord channel, as in PS5SX2. This is on from the start. "Session logs" in the settings (PS5SXP) turns it off.

A report holds PS5SXP's log (with the names of the files opened, the firmware and the chip), the settings that change how games run, and a random number that stands for the console. Names, passwords, addresses, the network settings, the recent games, play times and saves are left out. Sessions that only showed the shelf aren't sent. More in [installer/README.md](installer/README.md).

## Building

In WSL, with PS5SX2's toolchain folders in place (paths in `tools/env.sh`, own ones in `tools/env.local`):

    bash tools/make_sdk.sh   # once: the payload SDK for the installer and the helper -> ~/ps5sxp/sdk-1442
    bash build.sh all        # sync, compile, link, package -> ~/ps5sxp/out/PPSA99403
    bash build.sh host       # the same screens for this PC
    bash tests/check_shots.sh <folder>   # walks through them on lavapipe and saves pictures
    bash tests/check_umd.sh <folder>     # the same with a made-up UMD that is put in, copied, played and taken out
    make -C installer test   # the installer against a stand-in for GitHub
    bash tools/make_release.sh           # the release's zip and installer -> ~/ps5sxp/out

PPSSPP is cloned to `~/ps5sxp/ppsspp`. New files are in `overlay/`, changes to PPSSPP's own files in `patches/ppsspp-ps5.patch`. After changing those in the clone, run `bash tools/export_patch.sh`.

## Licence and credits

PPSSPP is GPL-2.0-or-later. This port's own files are GPL-3.0-or-later, so the title as a whole is under GPL-3.0 (`LICENSE`). Inter and PromptFont (by Yukari Hafner) are under the SIL Open Font License (`licenses/`). The installer has Mbed TLS and miniz in it. RADV is part of Mesa (MIT). FSR 3 frame generation follows AMD's FidelityFX SDK (MIT). The PS5 Vulkan and Mesa groundwork is by Mihawk.
