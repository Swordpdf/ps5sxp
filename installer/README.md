# PS5SXP Installer

A payload ELF for the console's ELF loader (port 9021). Each time it is sent, it gets the latest release of PS5SXP from GitHub and installs it when it is newer than what is there. PS5SXP ships it in its folder and sends it itself for an update (L2 on the shelf).

It is PS5SX2's installer, with its session logger.

| In the zip | On the console |
|---|---|
| `PPSA99403/...` | `/data/homebrew/PPSA99403/...`, replaced. The old files go to `backup/` first. |
| `PS5SXP/games`, `PSP`, `covers`, ... | The folder is made when missing. Nothing is written inside. |
| Texts at the top | `/data/PS5SXP-Installer/release-notes/<tag>/` |

The download's size and SHA-256 have to be what GitHub says. Every move is written to `journal.txt` before it happens, so an install that is cut off is undone or finished the next time. It doesn't install while PS5SXP runs, or over a newer build.

## The logger

PS5SXP sends this ELF at every start as well, with a note in it that says "logger": then it installs nothing and stays running, until the console is turned off. A copy sent by hand becomes the logger after its install. Only one runs at a time (`logger.lock`).

Every five seconds it looks whether the process in `/data/PS5SXP/pid.txt` is still there. When it is gone, `report.c` makes the report, which waits in `outbox/` until it is sent (at most 20, 60 MB). Nothing is read or sent while the console shuts down. A session that ended without the logger is sent at the next start.

- Sent: sessions with a game, a crash, a GPU hang or a failed start. The report says how many others there were.
- In it: `boot.log`, and from `ppsspp.ini` and the last game's own ini the sections in `SECTIONS`, without the keys in `PRIVATE`. The names in `NAMES` are taken out of the whole report, and IP and MAC addresses are masked.
- It goes to the Cloudflare Worker that PS5SX2 and PS5SX3 use (`RELAY_URL_DEFAULT`). The Worker picks the Discord channel by the report's first line, `PS5SXP session report`: don't change that line. The webhook is a secret of the Worker (`DISCORD_WEBHOOK_URL_PS5SXP`), not in the ELF. The Worker's source is not in this repository.

Empty files in `/data/PS5SXP-Installer`: `no-install` (do nothing), `reinstall` (once, even when up to date), `no-log-upload` (no logger; the settings write it), `send-shelf-logs` (also the sessions with only the shelf). `tester-name.txt` puts a name on the reports.

    ./fetch-deps.sh    # Mbed TLS 3.6.7 and miniz 3.1.1, SHA-256 checked
    make ps5           # build/ps5/PS5SXPInstaller.elf
    make test          # a PC build with ASan and UBSan against a local stand-in for GitHub
