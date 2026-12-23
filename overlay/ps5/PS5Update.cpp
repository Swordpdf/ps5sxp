// PS5SXP: sends the installer (installer/, PS5SXPInstaller.elf in the title's folder) to the console's ELF loader.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "UI/SXUpdate.h"
#include "ps5/PS5Title.h"

// installer/src/launch.h: the block the installer has in its file, with zeros after the marker.
static const char MARKER[] = "PS5SXP-INSTALLER-LAUNCH-1";
struct LaunchBlock {
	char marker[32];
	uint32_t magic, size, flags;
	int32_t pid;
	char tag[64], expected[64];
};
static_assert(sizeof(LaunchBlock) == 176);
constexpr uint32_t MAGIC = 0x49505853;
constexpr uint32_t START_AGAIN = 1;
constexpr uint32_t LOGGER = 2;

static const char LOGS_OFF[] = "/data/PS5SXP-Installer/no-log-upload";
static const char LOGGER_LOCK[] = "/data/PS5SXP-Installer/logger.lock";

static bool SendInstaller(uint32_t flags, const std::string &tag, const std::string &expected, std::string *error) {
	std::vector<char> elf;
	for (const char *path : { "/app0/PS5SXPInstaller.elf", "/data/homebrew/" PS5SXP_TITLE_ID "/PS5SXPInstaller.elf" }) {
		FILE *file = fopen(path, "rb");
		if (!file)
			continue;
		char part[65536];
		for (size_t n; (n = fread(part, 1, sizeof(part), file)) > 0;)
			elf.insert(elf.end(), part, part + n);
		fclose(file);
		break;
	}
	if (elf.empty()) {
		*error = "PS5SXPInstaller.elf is missing from PS5SXP's folder.";
		return false;
	}
	LaunchBlock block{};
	strcpy(block.marker, MARKER);
	size_t at = 0;
	while (at + sizeof(block) <= elf.size() && memcmp(&elf[at], &block, sizeof(block)) != 0)
		at++;
	if (at + sizeof(block) > elf.size()) {
		*error = "PS5SXPInstaller.elf isn't the one for this build.";
		return false;
	}
	block.magic = MAGIC;
	block.size = sizeof(block);
	block.flags = flags;
	block.pid = (int32_t)getpid();
	snprintf(block.tag, sizeof(block.tag), "%s", tag.c_str());
	snprintf(block.expected, sizeof(block.expected), "%s", expected.c_str());
	memcpy(&elf[at], &block, sizeof(block));

	const int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		*error = "No socket.";
		return false;
	}
	const timeval timeout{ 10, 0 };
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(9021);
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	size_t sent = 0;
	if (connect(fd, (sockaddr *)&addr, sizeof(addr)) == 0) {
		while (sent < elf.size()) {
			const ssize_t n = send(fd, &elf[sent], elf.size() - sent, 0);
			if (n <= 0)
				break;
			sent += n;
		}
		shutdown(fd, SHUT_WR);
	}
	printf("[update] %s: %zu of %zu bytes sent (errno %d)\n", flags & LOGGER ? "logger" : "installer", sent, elf.size(), errno);
	close(fd);
	if (sent != elf.size()) {
		*error = "No ELF loader answered. Run your jailbreak, then try again.";
		return false;
	}
	return true;
}

bool PS5_StartInstaller(const std::string &tag, const std::string &expected, std::string *error) {
	return SendInstaller(START_AGAIN, tag, expected, error);
}

bool PS5_LogsWanted() {
	return access(LOGS_OFF, F_OK) != 0;
}

void PS5_SetLogsWanted(bool wanted) {
	mkdir("/data/PS5SXP-Installer", 0777);
	if (wanted) {
		unlink(LOGS_OFF);
		PS5_StartLogger();
	} else {
		const int fd = open(LOGS_OFF, O_WRONLY | O_CREAT, 0666);
		if (fd >= 0)
			close(fd);
	}
}

void PS5_StartLogger() {
	std::thread([] {
		if (!PS5_LogsWanted()) {
			printf("[logs] switched off\n");
			return;
		}
		// One that runs holds the lock.
		const int fd = open(LOGGER_LOCK, O_RDWR);
		if (fd >= 0) {
			const bool running = flock(fd, LOCK_EX | LOCK_NB) != 0;
			close(fd);
			if (running) {
				printf("[logs] the logger runs already\n");
				return;
			}
		}
		std::string error;
		if (!SendInstaller(LOGGER, PS5SXP_TAG, "", &error))
			printf("[logs] no logger: %s\n", error.c_str());
	}).detach();
}
