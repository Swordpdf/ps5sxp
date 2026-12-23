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
- `tools/console/launch.c` (ps5-payload-sdk, sent to port 9021) starts the title from the PC.

Fixed on the way:
- `boot.log` stayed empty: stdout and stderr aren't descriptors 1 and 2 in a title, so use `fileno()`.
- FreeType looked HarfBuzz up with `dlopen()` and called through null: `FT_DISABLE_HARFBUZZ`.

Started a second time and reached the shelf again. After it was closed the log had no `closing` line and there was no `ppsspp.ini`: check that settings survive closing from the PS menu.

`boot.log` now has RADV's lines too and a frame count every 30 s: the shelf runs at 60.

Not checked: the buttons, sound that can be heard, the on-screen keyboard, a game with the recompiler, closing from the menu, the PS5 Pro.

A crash writes its registers and the module's base to the log (`PS5Crash.cpp`). `~/ps5sxp/link/llvm-pie.nm` has the addresses (text+X is X).

## Next (for 2026-12-24)
- Texture packs: offer the ones from PPSSPP's forum, <https://forums.ppsspp.org/forumdisplay.php?fid=36>, and download them on the console the way PS5SX2 does. PS5SX2's code for it is `ps5/frontend/fe_texpacks.cpp`, `fe_texwrite.h` and `fe_sevenzip.c`, with `host/texpacks_test.cpp`. To settle first: where each pack is hosted (many are links to other sites) and what its author allows.

## Open
- `PPSA99403` was picked because PS5SX2 and PS5SX3 don't use it. Nobody checked whether another homebrew does. It is in `sce_sys/param.json` and `overlay/ps5/PS5Title.h`; `package.sh` compares them.
- `attribute3` is PS5SX3's value (Pro memory and clock, 120 Hz allowed).
- The driver archive is PS5SX2's (`~/sx2radv`), used as it is.
- No HTTPS in this build, so PPSSPP's store and RetroAchievements may not connect.
- Homebrew without a disc ID gets a made-up one when it starts. It can differ from the one the shelf shows, and then "This game" on the shelf and in the pause menu are two different files. Retail games have a real ID.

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
- Updates: `SXUpdate.cpp` reads GitHub's latest release, `PS5Update.cpp` sends `PS5SXPInstaller.elf` to port 9021 with the title's process ID. `installer/` is PS5SX2's installer without its session logger. The version is in `SXUpdate.h` (`PS5SXP_VERSION`, `PS5SXP_TAG`): change both for a release. The installer reads the tag from `eboot.bin`.
- PPSSPP's intro, logos and About page are gone from the title, and `OwnName` in `Common/UI/Context.cpp` writes PS5SXP where its texts say PPSSPP. What is sent to servers (RetroAchievements) keeps PPSSPP's name, as they need it. The reports to PPSSPP's compatibility server are hidden: a port shouldn't send any.
- The intro is `overlay/UI/SXIntro.cpp`: 3.8 s, once per start, over the shelf that loads meanwhile. Any button plays the rest quickly. On a PC it needs `SX_INTRO=1`.
- The resolution goes up to 12x (5760x3264). On a PC a small program drew with it; on a PS5 nobody has tried what games run at.
