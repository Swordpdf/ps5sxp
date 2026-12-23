// PS5SXP: looks for a newer release on GitHub and starts the installer, as PS5SX2 does.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

// The build is sxp-<version, with dashes>: also the release's tag. The installer reads it from eboot.bin and compares the numbers.
#define PS5SXP_VERSION "0.2"
#define PS5SXP_TAG "sxp-0-2"

namespace SX {

struct UpdateStatus {
	enum State { IDLE, CHECKING, CURRENT, AVAILABLE, FAILED, STARTING, STARTED };
	State state = IDLE;
	std::string tag;    // The latest release's,
	std::string error;  // or what went wrong.
};

UpdateStatus GetUpdateStatus();
// Asks GitHub, on a thread of its own. Not while that's going on or the installer starts.
void CheckForUpdate();
// Sends the installer to the console's ELF loader. It waits until PS5SXP is closed: STARTED means close it.
void InstallUpdate();
// "sxp-0-2" as "0.2".
std::string VersionOf(const std::string &tag);
// < 0, 0, > 0: a is older, the same, newer. 2 when they can't be compared.
int CompareTags(const std::string &a, const std::string &b);

}  // namespace SX
