// PS5SXP: elevation. A title gets JIT memory and /data only once it was lifted out of its sandbox. PS5SXP sends its own
// helper (helper/helper.c, inside the eboot) to the console's ELF loader for that. When no loader answers: the request
// PS5SX2 makes, a file with the process ID in /download0, which etaHEN, OnionHEN and the PS5SX2 Helper watch for (the
// title ID has to be on their list), then the older command ports.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "Common/PS5Memory.h"
#include "ps5/PS5Title.h"

static const char REQUEST[] = "/download0/etahen_jailbreak";
static const char STAGED[] = "/download0/etahen_jailbreak.tmp";

// What counts is whether code memory works: the user ID doesn't always change.
static bool CanJit() {
	int handle = -1;
	if (sceKernelJitCreateSharedMemory(0, PS5Mem::PAGE, PS5Mem::PROT_RWX, &handle) != 0)
		return false;
	void *addr = nullptr;
	const bool ok = sceKernelJitMapSharedMemory(handle, PS5Mem::PROT_RWX, &addr) == 0 && addr;
	if (ok)
		sceKernelMunmap(addr, PS5Mem::PAGE);
	close(handle);
	return ok;
}

static const unsigned char HELPER[] = {
#include "ps5/PS5Helper.inc"
};

static bool AskOwnHelper() {
	static const char MARKER[] = "PS5SXP-ELEVATE-V1 pid=";
	constexpr size_t LENGTH = sizeof(MARKER) - 1;
	std::vector<char> elf(HELPER, HELPER + sizeof(HELPER));
	size_t at = 0;
	while (at + LENGTH + 16 < elf.size() && memcmp(&elf[at], MARKER, LENGTH) != 0)
		at++;
	if (at + LENGTH + 16 >= elf.size())
		return false;
	snprintf(&elf[at + LENGTH], 16, "%d", (int)getpid());

	const int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return false;
	timeval timeout{ 5, 0 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(9021);
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (connect(fd, (sockaddr *)&addr, sizeof(addr)) != 0) {
		printf("[elevate] no ELF loader on port 9021 (errno %d)\n", errno);
		close(fd);
		return false;
	}
	size_t sent = 0;
	while (sent < elf.size()) {
		const ssize_t n = send(fd, &elf[sent], elf.size() - sent, 0);
		if (n <= 0)
			break;
		sent += n;
	}
	shutdown(fd, SHUT_WR);
	// The helper's answer comes when everything is set.
	char text[256]{};
	size_t got = 0;
	while (got < sizeof(text) - 1 && !strstr(text, "elevated") && !strstr(text, "failed")) {
		const ssize_t n = recv(fd, text + got, sizeof(text) - 1 - got, 0);
		if (n <= 0)
			break;
		got += n;
	}
	close(fd);
	while (got && text[got - 1] == '\n')
		text[--got] = 0;
	printf("[elevate] own helper: %zu of %zu bytes sent, answer: %s\n", sent, elf.size(), got ? text : "none");
	return strstr(text, "elevated") != nullptr;
}

static bool AskByFile() {
	unlink(REQUEST);
	unlink(STAGED);
	const int fd = open(STAGED, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
	if (fd < 0) {
		printf("[elevate] %s can't be made (errno %d)\n", STAGED, errno);
		return false;
	}
	fchmod(fd, 0666);
	char text[32];
	const int len = snprintf(text, sizeof(text), "{\"PID\":%d}\n", (int)getpid());
	const bool written = write(fd, text, len) == len && fsync(fd) == 0;
	close(fd);
	if (!written || rename(STAGED, REQUEST) != 0) {
		printf("[elevate] the request wasn't written (errno %d)\n", errno);
		unlink(STAGED);
		return false;
	}
	// The request goes away when it's read. The rest takes the enabler a little longer.
	constexpr int STEP_US = 16667;
	int waited = 0;
	while (access(REQUEST, F_OK) == 0) {
		if (++waited > 600) {
			printf("[elevate] nobody read the request in 10 s: is " PS5SXP_TITLE_ID " on the enabler's list?\n");
			unlink(REQUEST);
			return false;
		}
		usleep(STEP_US);
	}
	for (int i = 0; i < 450; i++) {
		if (geteuid() == 0 || (i % 30 == 29 && CanJit()))
			break;
		usleep(STEP_US);
	}
	printf("[elevate] request read after %d ms, euid %d\n", waited * STEP_US / 1000, (int)geteuid());
	return true;
}

static bool AskByPort() {
	struct Command {
		int magic;
		int cmd;
		int pid;
		int ret;
		char msg1[0x500];
		char msg2[0x500];
	};
	static Command cmd;
	for (int port : { 9028, 9069 }) {
		memset(&cmd, 0, sizeof(cmd));
		cmd.magic = (int)0xDEADBEEF;
		cmd.cmd = 5;
		cmd.pid = (int)getpid();
		cmd.ret = -1337;
		const int fd = socket(AF_INET, SOCK_STREAM, 0);
		if (fd < 0)
			return false;
		timeval timeout{ 3, 0 };
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
		sockaddr_in addr{};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(port);
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		bool answered = false;
		if (connect(fd, (sockaddr *)&addr, sizeof(addr)) == 0 && send(fd, &cmd, sizeof(cmd), 0) == (ssize_t)sizeof(cmd)) {
			size_t got = 0;
			while (got < sizeof(cmd)) {
				const ssize_t n = recv(fd, (char *)&cmd + got, sizeof(cmd) - got, 0);
				if (n <= 0)
					break;
				got += n;
			}
			answered = got > 0 && cmd.ret == 0;
		}
		close(fd);
		printf("[elevate] port %d: %s\n", port, answered ? "done" : "no answer");
		if (answered)
			return true;
	}
	return false;
}

bool PS5_Elevate() {
	if (CanJit()) {
		printf("[elevate] already elevated\n");
		return true;
	}
	if (AskOwnHelper() && CanJit())
		return true;
	if (AskByFile() && CanJit())
		return true;
	AskByPort();
	const bool ok = CanJit();
	printf("[elevate] code memory: %s\n", ok ? "yes" : "NO");
	return ok;
}
