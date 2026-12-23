/* PS5SXP Installer: fixed names and limits. */
#pragma once

#define INSTALLER_NAME "PS5SXP Installer"
#define INSTALLER_VERSION "1.0"
#define INSTALLER_UA "PS5SXP-Installer/" INSTALLER_VERSION

#define INSTALLER_VARIANT ""

/* Where builds are published. */
#define GH_REPO "Swordpdf/ps5sxp"
#define GH_API_URL "https://api.github.com/repos/" GH_REPO "/releases/latest"
#define GH_DOWNLOAD_PREFIX "https://github.com/" GH_REPO "/releases/download/"

#define TITLE_ID "PPSA99403"

/* 1.4: how long a copy PS5SXP sent for an update waits for PS5SXP to close (launch.h). */
#define APP_EXIT_WAIT_SECONDS 90

/* Logical paths; plat_root() is put in front of them (empty on the PS5, a test folder on the host). */
#define P_DATA "/data"
#define P_APP "/data/homebrew/" TITLE_ID
#define P_PS5SXP "/data/PS5SXP"
#define P_WORK "/data/PS5SXP-Installer"

/* Limits for what we accept from GitHub. */
#define MAX_ZIP_BYTES (512ull << 20)
#define MAX_UNZIPPED_BYTES (1024ull << 20)
#define MAX_ZIP_ENTRIES 20000
#define MAX_ENTRY_NAME 512
#define MIN_FREE_MARGIN (64ull << 20)

