<div align="center">

<img src="docs/banner.webp" alt="PS5SXP: PSP games on your PS5" width="100%">

<br>

![PS5](https://img.shields.io/badge/PS5-jailbroken-4070f5?style=for-the-badge&labelColor=0b0f1e) ![Vulkan](https://img.shields.io/badge/Vulkan-RADV-8ec8ff?style=for-the-badge&labelColor=0b0f1e) ![License](https://img.shields.io/badge/license-GPL--3.0-9676ff?style=for-the-badge&labelColor=0b0f1e)

**[Install](#install)** · **[Buttons](#buttons)** · **[Frame generation](#frame-generation)** · **[Real UMDs](#play-your-real-umds)** · **[Discord](https://discord.gg/PS5SX2)** · **[Support on Ko-fi](https://ko-fi.com/sword95)**

</div>

PS5SXP plays PSP games on a jailbroken PS5. It's a native app with a 3D shelf, the look and the buttons of PS5SX2, and its own Vulkan driver built in.

<div align="center">
<img src="docs/intro.webp" alt="The intro: light draws a UMD, which opens into the name" width="75%">
</div>

## What it does

<table>
<tr>
<td width="50%" valign="top"><img src="docs/case.webp" alt="A God of War case turned to show its spine"><br><b>Cases you can turn</b><br>Real front, back and spine art, downloaded by your own console. Turn a case with the right stick, or click R3 to see its back.</td>
<td width="50%" valign="top"><img src="docs/umd.webp" alt="A Ratchet &amp; Clank UMD on the shelf"><br><b>Your real UMDs</b><br>Connect a PSP with a disc in it, and the UMD appears on the shelf, turning. Play it from there or copy it to the PS5.</td>
</tr>
<tr>
<td valign="top"><img src="docs/discs.webp" alt="The shelf with UMD discs"><br><b>Cases or discs</b><br>Show the shelf as boxes or as UMDs, each with its own disc art.</td>
<td valign="top"><img src="docs/themes.webp" alt="The five color themes"><br><b>Five colors</b><br>Blue, purple, red, green and orange. The intro follows your theme too.</td>
</tr>
</table>

- **Up to 12x the PSP's resolution.** 4x is about 1080p, 8x about 4K, 12x about 6K.
- **Frame generation** with FSR 3, or with Lossless 4.0 if you own it.
- **Settings for one game or for all of them**, in one menu, also while you play.
- **Save states, cheats, texture packs and RetroAchievements.**
- **Updates itself** with two presses, and never touches your games or saves.

<img src="docs/settings.webp" alt="The settings beside the shelf" width="100%">

> [!NOTE]
> This is early work, and few games have been tried so far. [docs/HANDOFF.md](docs/HANDOFF.md) says what was checked and what is known to go wrong.

## Install

You need a jailbroken PS5 with an ELF loader on port 9021.

1. Copy the `PPSA99403` folder to `/data/homebrew/`, and install it as a homebrew title, as with PS5SX2.
2. Put your games (ISO, CSO, CHD or PBP) in `/data/PS5SXP/games`. Or put them on a USB drive, in a folder named `PSP`, `games`, `ISO`, `roms` or `PS5SXP`.
3. Start PS5SXP. The covers download by themselves.

Once releases are public, `PS5SXPInstaller.elf` does step 1 for you: send it to the ELF loader, and it downloads, checks and installs the latest one.

<details>
<summary><b>Where things are, your own covers, and other loaders</b></summary>
<br>

| What | Where |
|---|---|
| Saves and settings | `/data/PS5SXP/PSP` |
| Log of the last start | `/data/PS5SXP/boot.log`, and the one before in `boot.1.log` |
| Downloaded covers | `/data/PS5SXP/covers/cache` |

**Covers** come from the [LaunchBox Games Database](https://gamesdb.launchbox-app.com). PS5SXP ships only a list of which picture belongs to which game, not the pictures. A game that has none gets a case drawn from its own pictures.

**Your own pictures come first:** `/data/PS5SXP/covers/ULUS10041.png` (or `.jpg`), `ULUS10041_back.png` and `ULUS10041_spine.png`. An empty file named `nodownload` in `covers` turns the downloads off.

**Leaving the sandbox:** PS5SXP brings its own helper (`helper/`), which runs for a moment at each start. Without an ELF loader, etaHEN, OnionHEN or the PS5SX2 Helper can do it, with `PPSA99403` on their jailbreak list.

</details>

## Buttons

| Button | In a game | On the shelf |
|---|---|---|
| **Cross** | Cross | Play |
| **Circle** | Circle | Back |
| **Square** | Square | The game's settings |
| **Triangle** | Triangle | Files |
| **D-pad** | D-pad | Move along the shelf |
| **Left stick** | The PSP's stick | |
| **L1, R1** | L, R | Jump five games |
| **L2** | | System update |
| **R2** | Fast forward while held | Search |
| **Right stick, R3** | | Turn the case |
| **Options** | Start | Play |
| **Touchpad** | Left half: Select. Right half: pause menu | |

**In the settings:** triangle puts a row back, L1 and R1 choose between this game and all games, L2 and R2 change the tab, and circle goes back.

## Play your real UMDs

You need a PSP with custom firmware and a USB cable.

1. On the PSP, press Select for its menu and set "USB device" to "UMD Disc".
2. Connect it to the PS5 while PS5SXP shows the shelf. The disc drops in, turning.
3. Press cross, and choose **Play from the UMD** or **Copy to the PS5**.

A copy goes to `/data/PS5SXP/games` and plays without the PSP. This is new. It has been seen working with a real PSP and Killzone: Liberation, played from the UMD at 4K.

## Frame generation

It makes a frame between two of the game's. Motion looks smoother, and the picture comes a little later. Turn it on under "Frame generation" in the settings.

| Method | What it needs |
|---|---|
| **FSR 3** | Built in, from [ps5-framegen](https://github.com/Swordpdf/ps5-framegen) |
| **Lossless 4.0** | Needs your own `Lossless.dll` from Lossless Scaling on Steam (file version 3.3.0.0), at `/data/PS5SXP/lossless/Lossless.dll`. PS5SXP doesn't come with it |

Games that run at 30 fps gain on any display. Games that run at 60 fps need one that takes 120 Hz. It rests in menus, with fast forward, when a game's frame rate jumps around, and when it slows the game down.

To see what it does, turn on "Info box" under "Picture". It shows the frame rate, how busy the console is and the resolution. "FPS graph" adds the last minute as a graph.

## Updates

Press L2 on the shelf to look for a new release, then cross twice to get it. PS5SXP closes, updates and opens again. Your games, saves and settings stay, and an update that is cut off is undone the next time.

**Consoles can only see releases of a public repository.** While this one is private, PS5SXP says that no release is out.

## Session logs

After a game or a crash, PS5SXP sends that session's log to the developers' Discord channel, so problems can be fixed. This is on from the start. Turn it off with "Session logs" in the settings, under PS5SXP.

A report has the log (with the names of the files opened, the firmware and the chip), the settings that change how games run, and a random number that stands for your console. It leaves out names, passwords, addresses, network settings, recent games, play times and saves. Sessions that only showed the shelf aren't sent. More in [installer/README.md](installer/README.md).

## Building

<details>
<summary><b>For developers</b></summary>
<br>

In WSL, with PS5SX2's toolchain folders in place (paths in `tools/env.sh`, own ones in `tools/env.local`):

    bash tools/make_sdk.sh   # once: the payload SDK for the installer and the helper -> ~/ps5sxp/sdk-1442
    bash build.sh all        # sync, compile, link, package -> ~/ps5sxp/out/PPSA99403
    bash build.sh host       # the same screens for this PC
    bash tests/check_shots.sh <folder>   # walks through them on lavapipe and saves pictures
    bash tests/check_umd.sh <folder>     # the same with a made-up UMD that is put in, copied, played and taken out
    make -C installer test   # the installer against a stand-in for GitHub
    bash tools/make_release.sh           # the release's zip and installer -> ~/ps5sxp/out

PPSSPP is cloned to `~/ps5sxp/ppsspp`. New files are in `overlay/`, changes to PPSSPP's own files in `patches/ppsspp-ps5.patch`. After changing those in the clone, run `bash tools/export_patch.sh`.

A release is a tag like `sxp-0-2` with the zip that `tools/make_release.sh` makes.

</details>

## Credits and licence

PS5SXP is built on [PPSSPP](https://www.ppsspp.org/) 2.0.2 by Henrik Rydgard and the PPSSPP contributors, who made the emulator. PS5SXP is a separate project: please don't ask them for help with it.

The PS5 Vulkan and Mesa groundwork is by Mihawk.

<details>
<summary><b>Licences</b></summary>
<br>

PPSSPP is GPL-2.0-or-later. This port's own files are GPL-3.0-or-later, so the title as a whole is under GPL-3.0 (`LICENSE`). Inter and PromptFont (by Yukari Hafner) are under the SIL Open Font License (`licenses/`). The installer has Mbed TLS and miniz in it. RADV is part of Mesa (MIT). FSR 3 frame generation follows AMD's FidelityFX SDK (MIT).

</details>

<div align="center">
<br>
<b><a href="https://discord.gg/PS5SX2">Join the Discord</a></b> · <b><a href="https://ko-fi.com/sword95">Support the project</a></b>
<br><br>
<sub>Game covers and names belong to their publishers. PS5SXP comes with no games and isn't connected to Sony.</sub>
</div>
