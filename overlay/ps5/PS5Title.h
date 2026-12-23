// PS5SXP: what the title's own files (this folder) share.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#define PS5SXP_TITLE_ID "PPSA99403"

// PS5Elevate.cpp. Asks the homebrew enabler to elevate the title: true once code memory can be had.
bool PS5_Elevate();

// PS5Update.cpp. Sends the installer for an update to the release `expected`. It waits until the title is closed.
bool PS5_StartInstaller(const std::string &tag, const std::string &expected, std::string *error);

// The logger: the installer's ELF again, which stays running and sends this session's log when the title has closed. Does
// nothing when it's switched off or one runs already. The switch is a file the logger looks at too.
void PS5_StartLogger();
bool PS5_LogsWanted();
void PS5_SetLogsWanted(bool wanted);

// PS5Crash.cpp. A fault nothing handles is written to the log, then the title closes.
void PS5_InstallCrashLog();

// PS5Pad.cpp
void PS5_PadStart();
void PS5_PadStop();
void PS5_PadRumble(int ms);

// PS5Audio.cpp
void PS5_AudioStart();
void PS5_AudioStop();

// PS5System.cpp
bool PS5_QuitRequested();
bool PS5_RestartRequested();
void PS5_RunMainThreadTasks();
void PS5_Notify(const std::string &text);
void PS5_SetDisplay(int width, int height, float hz);

// Closes the title. Doesn't return.
[[noreturn]] void PS5_Exit(int status);
