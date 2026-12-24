// PS5SXP: a real UMD, in a PSP that's connected by USB. Its custom firmware ("USB device: UMD Disc") shows the disc as a drive with one
// file, the disc's image. The shelf looks for it, plays from it and copies it.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Common/File/Path.h"

namespace SX {

struct UmdDisc {
	Path path;         // Empty: there's none.
	int64_t size = 0;
	int64_t time = 0;
	std::string head;  // The image's volume descriptor: another disc has another one.
	bool operator==(const UmdDisc &other) const { return path == other.path && size == other.size && time == other.time && head == other.head; }
	bool operator!=(const UmdDisc &other) const { return !(*this == other); }
};

// The USB drives' folders, whether there's a drive or not.
std::vector<Path> DriveFolders();
// Whether an image is a PSP game's, from its volume descriptor. That goes to head.
bool IsPspImage(const Path &path, std::string *head = nullptr);
// Looks on the drives. before is what the last look found: the disc isn't read again when it's still that one. Not for the main thread.
UmdDisc FindUmd(const UmdDisc &before);

// The disc the shelf shows. From any thread.
void SetUmd(const UmdDisc &disc);
UmdDisc CurrentUmd();
bool IsUmd(const Path &path);
// The shelf is back: no game reads the disc any more, a copy goes on.
void UmdGameEnded();

struct UmdCopy {
	enum State { NONE, RUNNING, DONE, FAILED, STOPPED } state = NONE;
	std::string title, error;
	Path from, to;
	int64_t done = 0, total = 0;
	double seconds = 0.0;  // Spent copying, without the pauses.
	int number = 0;        // Another one for each copy.
};
void StartUmdCopy(const UmdDisc &disc, const std::string &title, const std::string &id);
void StopUmdCopy();
UmdCopy GetUmdCopy();
// The disc's copy on the PS5, empty when there's none.
Path CopyOfUmd(const UmdDisc &disc, const std::string &title, const std::string &id);
// What a copy left behind when PS5SXP was closed during it.
void CleanUmdCopies();

}  // namespace SX
