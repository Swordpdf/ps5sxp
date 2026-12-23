# PS5SXP Installer

A payload ELF for the console's ELF loader (port 9021). Each time it is sent, it gets the latest release of PS5SXP from GitHub and installs it when it is newer than what is there. PS5SXP ships it in its folder and sends it itself for an update (L2 on the shelf).

It is PS5SX2's installer without the session logger: it keeps and sends nothing.

| In the zip | On the console |
|---|---|
| `PPSA99403/...` | `/data/homebrew/PPSA99403/...`, replaced. The old files go to `backup/` first. |
| `PS5SXP/games`, `PSP`, `covers`, ... | The folder is made when missing. Nothing is written inside. |
| Texts at the top | `/data/PS5SXP-Installer/release-notes/<tag>/` |

The download's size and SHA-256 have to be what GitHub says. Every move is written to `journal.txt` before it happens, so an install that is cut off is undone or finished the next time. It doesn't install while PS5SXP runs, or over a newer build.

Empty files in `/data/PS5SXP-Installer`: `no-install` (do nothing), `reinstall` (once, even when up to date).

    ./fetch-deps.sh    # Mbed TLS 3.6.7 and miniz 3.1.1, SHA-256 checked
    make ps5           # build/ps5/PS5SXPInstaller.elf
    make test          # a PC build with ASan and UBSan against a local stand-in for GitHub
