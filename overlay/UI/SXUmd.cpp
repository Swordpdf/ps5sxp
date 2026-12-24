// PS5SXP: a real UMD, in a PSP that's connected by USB.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include "ppsspp_config.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <thread>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "Common/Data/Text/Parsers.h"
#include "Common/File/DirListing.h"
#include "Common/File/DiskFree.h"
#include "Common/File/FileUtil.h"
#include "Common/StringUtils.h"
#include "Common/Thread/ThreadUtil.h"
#include "Common/TimeUtil.h"
#include "Core/Config.h"
#include "UI/SXUmd.h"

// Core/System.cpp: asked about each disc image that a game starts from: 1 to read all of it to memory while the game runs, 2 for the last
// 256 MB of what was read, 0 for neither.
extern int (*g_isoToMemory)(const Path &path);

namespace SX {

constexpr int64_t MOST = 1900LL << 20;  // A UMD holds 1.8 GB.
constexpr const char *PART = ".umdpart";

static std::mutex g_lock;
static UmdDisc g_disc;
static UmdCopy g_copy;
static std::atomic<bool> g_stop{ false };
static std::atomic<bool> g_playing{ false };

std::vector<Path> DriveFolders() {
	std::vector<Path> drives;
#if PPSSPP_PLATFORM(PS5)
	const std::string root = "/mnt";
#else
	const char *test = getenv("SX_DRIVES");  // A folder with usb0 and so on, for the checks on a PC.
	if (!test)
		return drives;
	const std::string root = test;
#endif
	for (int i = 0; i < 8; i++)
		drives.push_back(Path(root + "/usb" + std::to_string(i)));
	for (int i = 0; i < 2; i++)
		drives.push_back(Path(root + "/ext" + std::to_string(i)));
	return drives;
}

bool IsPspImage(const Path &path, std::string *head) {
	const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return false;
	std::string sector(2048, '\0');
	const bool read = pread(fd, &sector[0], sector.size(), 16 * 2048) == (ssize_t)sector.size();
	close(fd);
	if (!read || memcmp(&sector[1], "CD001", 5) != 0 || memcmp(&sector[8], "PSP GAME", 8) != 0)
		return false;
	if (head)
		*head = std::move(sector);
	return true;
}

UmdDisc FindUmd(const UmdDisc &before) {
	for (const Path &drive : DriveFolders()) {
		std::vector<File::FileInfo> files;
		if (!File::GetFilesInDir(drive, &files))
			continue;
		const File::FileInfo *image = nullptr;
		bool named = false;
		int others = 0;
		for (const File::FileInfo &file : files) {
			if (file.name.empty() || file.name[0] == '.' || strcasecmp(file.name.c_str(), "System Volume Information") == 0)
				continue;
			const bool umd = strcasecmp(file.name.c_str(), "UMD9660.ISO") == 0;
			if (!file.isDirectory && !named && (umd || (!image && endsWithNoCase(file.name, ".iso")))) {
				others += image != nullptr;
				image = &file;
				named = umd;
			} else {
				others++;
			}
		}
		// Whatever it's called, it's the only thing there. A drive with more on it is a drive.
		if (!image || (others && !named))
			continue;
		struct stat st{};
		if (stat(image->fullName.c_str(), &st) != 0 || st.st_size <= 17 * 2048 || st.st_size > MOST)
			continue;
		UmdDisc disc;
		disc.path = image->fullName;
		disc.size = st.st_size;
		disc.time = st.st_mtime;
		if (before.path == disc.path && before.size == disc.size && before.time == disc.time)
			return before;
		if (IsPspImage(disc.path, &disc.head))
			return disc;
	}
	return UmdDisc();
}

static int ToMemory(const Path &path) {
	const bool umd = IsUmd(path);
	// The copy waits meanwhile: the drive in a PSP is too slow for both.
	g_playing = umd;
	// The graphics have run out of memory at 11x and 12x without a disc in it.
	return !umd ? 0 : g_Config.iInternalResolution > 8 ? 2 : 1;
}

void SetUmd(const UmdDisc &disc) {
	std::lock_guard<std::mutex> guard(g_lock);
	g_disc = disc;
	g_isoToMemory = &ToMemory;
}

UmdDisc CurrentUmd() {
	std::lock_guard<std::mutex> guard(g_lock);
	return g_disc;
}

bool IsUmd(const Path &path) {
	std::lock_guard<std::mutex> guard(g_lock);
	return !g_disc.path.empty() && g_disc.path == path;
}

void UmdGameEnded() {
	g_playing = false;
}

UmdCopy GetUmdCopy() {
	std::lock_guard<std::mutex> guard(g_lock);
	return g_copy;
}

void StopUmdCopy() {
	g_stop = true;
}

static Path GamesFolder() {
	return g_Config.memStickDirectory / "games";
}

static std::string CopyName(const std::string &title, const std::string &id) {
	std::string name;
	for (const char c : title)
		name += (unsigned char)c < 32 || strchr("/\\:*?\"<>|", c) ? ' ' : c;
	// Not in the middle of a character.
	if (name.size() > 120) {
		size_t end = 120;
		while (end > 0 && ((unsigned char)name[end] & 0xC0) == 0x80)
			end--;
		name.resize(end);
	}
	std::string clean;
	for (const char c : name) {
		if (c != ' ' || (!clean.empty() && clean.back() != ' '))
			clean += c;
	}
	while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.'))
		clean.pop_back();
	while (!clean.empty() && clean[0] == '.')
		clean.erase(0, 1);
	if (clean.empty())
		clean = "UMD";
	return id.empty() ? clean : clean + " [" + id + "]";
}

static Path NamedCopy(const std::string &name, int n) {
	return GamesFolder() / (name + (n > 1 ? " (" + std::to_string(n) + ")" : "") + ".iso");
}

Path CopyOfUmd(const UmdDisc &disc, const std::string &title, const std::string &id) {
	const std::string name = CopyName(title, id);
	for (int n = 1; n < 10; n++) {
		const Path path = NamedCopy(name, n);
		struct stat st{};
		std::string head;
		if (stat(path.c_str(), &st) != 0)
			break;
		if (st.st_size == disc.size && IsPspImage(path, &head) && head == disc.head)
			return path;
	}
	return Path();
}

void CleanUmdCopies() {
	std::vector<File::FileInfo> files;
	if (!File::GetFilesInDir(GamesFolder(), &files))
		return;
	for (const File::FileInfo &file : files) {
		if (!file.isDirectory && endsWith(file.name, PART))
			unlink(file.fullName.c_str());
	}
}

static std::string Copy(const UmdDisc &disc, const Path &to) {
	File::CreateFullPath(GamesFolder());
	int64_t space = 0;
	if (free_disk_space(GamesFolder(), space) && space < disc.size + (256LL << 20))
		return "It needs " + NiceSizeFormat(disc.size) + ", and " + NiceSizeFormat(std::max<int64_t>(0, space)) + " are free.";

	const std::string part = to.ToString() + PART;
	const int in = open(disc.path.c_str(), O_RDONLY | O_CLOEXEC);
	if (in < 0)
		return "The UMD can't be opened.";
	const int out = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
	if (out < 0) {
		close(in);
		return StringFromFormat("The file can't be made (error %d).", errno);
	}
	constexpr int64_t CHUNK = 512 * 1024;
	std::vector<uint8_t> data(CHUNK);
	std::string error;
	int64_t at = 0;
	int failed = 0;
#if !PPSSPP_PLATFORM(PS5)
	const int slow = getenv("SX_UMD_KBPS") ? atoi(getenv("SX_UMD_KBPS")) : 0;
#endif
	while (at < disc.size && !g_stop) {
		if (g_playing) {
			sleep_ms(200, "umd-copy");
			continue;
		}
		// Taken out: the shelf saw it. An open file can still give what's in memory.
		if (!IsUmd(disc.path)) {
			error = "The UMD was taken out.";
			break;
		}
		const double start = time_now_d();
		const ssize_t got = pread(in, data.data(), (size_t)std::min(CHUNK, disc.size - at), at);
		if (got <= 0) {
			// A drive in a PSP may have to start turning again.
			if (++failed >= 6) {
				error = "The UMD can't be read any more.";
				break;
			}
			sleep_ms(500, "umd-copy");
			continue;
		}
		failed = 0;
		for (ssize_t written = 0; written < got && error.empty();) {
			const ssize_t n = write(out, &data[written], got - written);
			if (n <= 0)
				error = errno == ENOSPC ? "The PS5's drive is full." : StringFromFormat("The file can't be written (error %d).", errno);
			else
				written += n;
		}
		if (!error.empty())
			break;
		at += got;
#if !PPSSPP_PLATFORM(PS5)
		if (slow > 0)
			sleep_ms((int)(got / 1024 * 1000 / slow), "umd-copy");
#endif
		std::lock_guard<std::mutex> guard(g_lock);
		g_copy.done = at;
		g_copy.seconds += time_now_d() - start;
	}
	close(in);
	if (error.empty() && !g_stop && fsync(out) != 0)
		error = StringFromFormat("The file can't be written (error %d).", errno);
	if (close(out) != 0 && error.empty())
		error = StringFromFormat("The file can't be written (error %d).", errno);
	// Not half of one disc and half of another.
	std::string head;
	if (error.empty() && !g_stop && (!IsPspImage(disc.path, &head) || head != disc.head))
		error = "The UMD was taken out.";
	if (error.empty() && !g_stop && rename(part.c_str(), to.c_str()) != 0)
		error = StringFromFormat("The file can't be renamed (error %d).", errno);
	if (!error.empty() || g_stop)
		unlink(part.c_str());
	return error;
}

void StartUmdCopy(const UmdDisc &disc, const std::string &title, const std::string &id) {
	{
		std::lock_guard<std::mutex> guard(g_lock);
		if (g_copy.state == UmdCopy::RUNNING || disc.path.empty())
			return;
		const std::string name = CopyName(title, id);
		Path to;
		// Never over a file that's there.
		for (int n = 1; n < 100; n++) {
			to = NamedCopy(name, n);
			if (!File::Exists(to))
				break;
		}
		const int number = g_copy.number + 1;
		g_copy = UmdCopy();
		g_copy.number = number;
		g_copy.state = UmdCopy::RUNNING;
		g_copy.title = title;
		g_copy.from = disc.path;
		g_copy.to = to;
		g_copy.total = disc.size;
		g_stop = false;
	}
	std::thread([disc] {
		SetCurrentThreadName("UmdCopy");
		const Path to = GetUmdCopy().to;
		printf("[umd] copying %s, %lld bytes\n", disc.path.c_str(), (long long)disc.size);
		const std::string error = Copy(disc, to);
		std::lock_guard<std::mutex> guard(g_lock);
		g_copy.error = error;
		g_copy.state = !error.empty() ? UmdCopy::FAILED : g_copy.done < g_copy.total ? UmdCopy::STOPPED : UmdCopy::DONE;
		printf("[umd] copy %s after %lld bytes, %.0f s\n", !error.empty() ? error.c_str() : g_copy.state == UmdCopy::DONE ? "done" : "stopped",
			(long long)g_copy.done, g_copy.seconds);
	}).detach();
}

}  // namespace SX
