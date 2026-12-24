# State of the port (2026-12-23)

## Checked
- All of PPSSPP compiles for the PS5 target. The title links with no missing symbols; `link.sh` stops if the console's C++ runtime gets mixed with ours (exceptions would crash).
- The eboot is signed and the tool reports its integrity as valid.
- On a PC (lavapipe): the shelf, sheet, per-game settings, file browser, a PSP program booting, pause, saving and loading a state, restart, exit to the shelf, 1080p and 4K.

## On a console
First boot 2026-12-23 on a base PS5 (firmware 9.40): elevated in under 0.1 s, PPSSPP set up, 3840x2160 at 59.94 Hz, pad and sound opened, first frame. It was not seen to stop in the next minutes. The owner sees the shelf on the TV.

What it took:
- ShadowMount+ registers the title from `/data/homebrew/PPSA99403`.
- Its own helper (`helper/helper.c`, inside the eboot) lifts it out of the sandbox at each start, through the ELF loader on port 9021. Tested after a restart of the console with no other helper running. The first boots used the PS5SX2 Helper and `/data/whitelist.txt`; that way is still there for when no loader answers.
- After a restart of the console the jailbreak, its ELF loader and ShadowMount+ have to be loaded.
- The helper and the installer link the payload SDK's start-up code, which exits at once on a firmware it doesn't know. Since 2026-12-24 they are built with v0.50 plus the start-up code of commit dfcd88c (`tools/make_sdk.sh`), which knows up to 14.42, and `patches/payload-sdk-crt.patch`, which stops it from searching kernel memory for the IOMMU at every start; 0.1 and 0.2 have v0.42's, which stops at 13.60. The build fails when a payload doesn't know 14.42 (`tools/check_firmware.sh`). `eboot.bin` has its own start-up code and none of the SDK's kernel functions. Run on the base PS5 on 2026-12-23: the helper answered "elevated" and the logger sent a report. Not run on 14.x.
- `tools/console/launch.c` (ps5-payload-sdk, sent to port 9021) starts the title from the PC.

Fixed on the way:
- `boot.log` stayed empty: stdout and stderr aren't descriptors 1 and 2 in a title, so use `fileno()`.
- FreeType looked HarfBuzz up with `dlopen()` and called through null: `FT_DISABLE_HARFBUZZ`.

Started a second time and reached the shelf again. After it was closed the log had no `closing` line and there was no `ppsspp.ini`: check that settings survive closing from the PS menu.

`boot.log` now has RADV's lines too and a frame count every 30 s: the shelf runs at 60.

Not checked: the buttons, sound that can be heard, the on-screen keyboard, a game with the recompiler, closing from the menu, the PS5 Pro.

A crash writes its registers and the module's base to the log (`PS5Crash.cpp`). `~/ps5sxp/link/llvm-pie.nm` has the addresses (text+X is X).

## Next (for 2026-12-24)
- Real UMDs (2026-12-23, `SXUmd.cpp`): seen working on a console with a real PSP (a video, 2026-12-23): Killzone: Liberation (UCUS98646, 554.69 MB) came up on the shelf by itself and played from the UMD at 3840x2176, mostly at 60 frames a second. Copying was only tested on a PC. The PSP's file is `UMD9660.ISO`; any drive with nothing but one PSP image counts too. The disc is read to memory while its game runs (all of it, above 8x only 256 MB). Not known yet: how fast a PSP reads, and whether the PS5 notices a changed disc without the cable being pulled.
- `pid.txt` (2026-12-23): on the base PS5 `/data/PS5SXP` belongs to user 1, and after elevation (user 0) no file can be made in it, so the logger saw no session. It's now written before elevation, and the base PS5's reports arrive (Ratchet & Clank, 2026-12-23).
- God of War: Ghost of Sparta (console 29f6a6) stops at 11x and 12x: `vmaCreateImage` fails with VK_ERROR_OUT_OF_DEVICE_MEMORY for a 6144x3264 image. To do: free memory or go down a step instead of stopping.
- Texture packs: offer the ones from PPSSPP's forum, <https://forums.ppsspp.org/forumdisplay.php?fid=36>, and download them on the console the way PS5SX2 does. PS5SX2's code for it is `ps5/frontend/fe_texpacks.cpp`, `fe_texwrite.h` and `fe_sevenzip.c`, with `host/texpacks_test.cpp`. To settle first: where each pack is hosted (many are links to other sites) and what its author allows.

## Open
- `PPSA99403` was picked because PS5SX2 and PS5SX3 don't use it. Nobody checked whether another homebrew does. It is in `sce_sys/param.json` and `overlay/ps5/PS5Title.h`; `package.sh` compares them.
- `attribute3` is PS5SX3's value (Pro memory and clock, 120 Hz allowed).
- The driver archive is PS5SX2's (`~/sx2radv`), used as it is.
- No HTTPS in this build, so RetroAchievements may not connect. PPSSPP's store (Files, "Homebrew & Demos") works over HTTP.
- A tester of 0.1 got an error with Cave Story from that store (2026-12-23). The log doesn't say which. Every name lookup PPSSPP makes went through the SDK's `getaddrinfo()`, which fails when it can't list the network interfaces, so `DNSResolve` now asks the console's resolver, as the covers do. PPSSPP's errors are in `boot.log` from now on. Not confirmed on a console.
- Indiana Jones and the Staff of Kings (ULES00939), a tester's video, 2026-12-23: thin bright vertical lines at 10x, none at 6x; the tester says from 8x (4K) up. They are 32 PSP pixels apart with faint copies 4 pixels to each side, so probably the game's glow, drawn in 32-pixel strips and blurred. Guess, not proven: the strips' edges are about 1/16 pixel off, which only reaches a pixel's center from 8x. 007 (ULUS10080) looks the same at 4x and 8x on the PC. PPSSPP has fixes for such seams per game in `compat.ini` (`SnapHalfPixelSprites`, `SnapVertexXY`, `NativeResolutionFramebuffer`); this game is in none. Needed: a frame dump of that room (Controls, Buttons, "Create frame dump"; `/data/PS5SXP/ppsspp/PSP/SYSTEM/DUMP/`), to replay here at 8x.
- PS1 games: this PPSSPP runs them with the PS1 emulator in the PSP's own firmware (`docs/POPS.md` in PPSSPP). The player has to install firmware 6.60 or 6.61 from an official updater. Not tried here, and the shelf doesn't list PS1 discs.
- Homebrew without a disc ID gets a made-up one when it starts. It can differ from the one the shelf shows, and then "This game" on the shelf and in the pause menu are two different files. Retail games have a real ID.

## Frame generation and the info box

On the base PS5 (2026-12-23) Lossless 4.0 works at 4K: 6.8 ms of GPU time a picture, 7.0 at most, ready in 2.7 s, and the display switched to 119.88 Hz. FSR 3 was not measured there.

- `overlay/Common/GPU/Vulkan/FrameGen/SXFrameGen.cpp` sits before PPSSPP's present: it copies the finished picture, makes the one in between and presents that first. `ps5_framegen_pacing.h` decides when (ps5-framegen's, `tests/test_pacing.cpp`). What it needs to know of the game comes from `MarkFrameForFrameGen` in `EmuScreen.cpp`.
- With it on, a running game asks for 120 Hz and the swapchain is made again (`FrameGenChanged`). The base PS5 did it, the testers' consoles had only offered 59.94 Hz before.
- FSR 3 is ps5-framegen's engine, with the finest search left out above 1080p.
- Lossless 4.0: `LsfgShaders.cpp` reads the shaders out of the player's DLL, checks their SHA-256 and turns them into GLSL. The text is the same as the public pack builder's for all 32. `LsfgEngine.cpp` runs the passes listed in `assets/framegen` (flow scale: 4K 50 %, 1440p 75 %, 1080p 100 %). Never put the DLL or its shaders in this repository.
- On a PC: `SX_HZ=119.88` sets the display's rate, `SX_LOSSLESS=<dll>` the file, `SX_FG_DUMP=<folder>` writes the game's and the made pictures. Drawing on the CPU is slow, so it soon pauses itself there.
- The info box (`SXInfoBox.cpp`) is PS5SX2's, on from the start as there. Loads are the threads' own processor time. If a console can't tell, they are left out.

## The 3D shelf and the covers

- `overlay/UI/SXScreens.cpp` has PS5SX2's camera, places, light and movements (`fe_app.cpp`, `shaders/box.frag`), drawn with PPSSPP's 2D drawing on planes in space (`Canvas::PushPlane`). A case is convex, so the faces turned to the eye are drawn and no depth buffer is needed.
- `overlay/UI/SXCovers.cpp` finds and downloads the pictures on a thread, nearest the selection first. `overlay/ps5/https` is PS5SX2's HTTPS client with mbedTLS and Mozilla's roots.
- `overlay/assets/psp-covers.txt` is made by `tools/make_covers_index.py` from LaunchBox's daily export and PPSSPP's disc list: 2,609 of 2,905 disc IDs, and 3,102 titles for the store's games. The matches were looked over, not checked one by one.
- LaunchBox has two picture servers. On 2026-12-23 `images.launchbox-app.com` was down for maintenance, so `gamesdb-images.launchbox.gg` is asked first and the other when it fails.
- Seen on a PC, with real covers downloaded: front, spine, back, turning, starting a game, 1080p and 4K. `tests/check_shots.sh` has a `turn` run.
- Buttons are PS5SX2's (`fe_app.cpp`, `fe_ingame.cpp`), and so is the row at the bottom: sizes, order, words and PromptFont's symbols (it stands in for the sans-serif's italic). Triangle on the shelf opens the file browser, as there is no QR page. Triangle in the settings is `ResetSetting`.
- On the base PS5, 2026-12-23: the two games there (ULUS10080, UCUS98633) got all five pictures there are for them over the console's own connection, and the shelf ran at 1788 frames in 30 s at 4K. Turning with the DualSense was not confirmed from here.
- The build before this one ran a game on the console for minutes, at 30 frames a second on the screen, without a crash. `ppsspp.ini` was there afterwards.

## Settings, search, updates, name

- `overlay/UI/SXPages.cpp` turns PPSSPP's own settings lists (`SettingsPage`) into the sheet's rows, sorted into eight categories by `CategoryOf`. What a PS5 has no use for is in `Useless`. A setting PPSSPP adds later shows up without work here. For one game only settings that can be saved per game are shown. The hidden views do what PPSSPP does when a setting changes.
- Search is `ShelfView::FindMatches`: title, file name or disc ID. The text comes from the PS5's keyboard.
- Updates: `SXUpdate.cpp` reads GitHub's latest release, `PS5Update.cpp` sends `PS5SXPInstaller.elf` to port 9021 with the title's process ID. `installer/` is PS5SX2's installer. The version is in `SXUpdate.h` (`PS5SXP_VERSION`, `PS5SXP_TAG`): change both for a release. The installer reads the tag from `eboot.bin`.
- PPSSPP's intro, logos and About page are gone from the title, and `OwnName` in `Common/UI/Context.cpp` writes PS5SXP where its texts say PPSSPP. What is sent to servers (RetroAchievements) keeps PPSSPP's name, as they need it. The reports to PPSSPP's compatibility server are hidden: a port shouldn't send any.
- The intro is `overlay/UI/SXIntro.cpp`: 4.15 s, once per start, over the shelf that loads meanwhile. Two streaks of light trace a UMD, it turns until it's edge-on, and that line opens into the name. All of it is drawn, in the theme's colors. Any button plays the rest quickly. On a PC it needs `SX_INTRO=1`, or a lower number for slow motion.
- The resolution goes up to 12x (5760x3264). On a PC a small program drew with it; on a PS5 nobody has tried what games run at.
