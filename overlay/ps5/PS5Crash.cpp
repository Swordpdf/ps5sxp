// PS5SXP: the crash log. Addresses are printed relative to the eboot, for build/llvm-pie.elf (addr2line).
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <unistd.h>

#include "ps5/PS5Title.h"

extern "C" char __orbis_text_start[] __attribute__((weak));
extern "C" char __orbis_text_end[] __attribute__((weak));
extern "C" char __executable_start[] __attribute__((weak));

static std::atomic<bool> g_crashed;

static bool InEboot(uint64_t addr) {
	return addr >= (uint64_t)__orbis_text_start && addr < (uint64_t)__orbis_text_end;
}

static void OnCrash(int sig, siginfo_t *info, void *context) {
	if (g_crashed.exchange(true)) {
		// Another thread's, or one from in here.
		for (;;)
			sleep(1);
	}
	// FreeBSD's registers, 0x40 bytes into the console's context.
	const uint64_t *mc = (const uint64_t *)((const uint8_t *)context + 0x40);
	const uint64_t rip = mc[0xa0 / 8], rsp = mc[0xb8 / 8], rbp = mc[0x48 / 8];
	const uint64_t base = (uint64_t)__orbis_text_start;
	printf("\n[crash] signal %d, address %016llx, rip %016llx (text+%llx), rsp %016llx, thread %p\n", sig,
		(unsigned long long)mc[0x88 / 8], (unsigned long long)rip, (unsigned long long)(rip - base), (unsigned long long)rsp, (void *)pthread_self());
	static const char *const names[] = { "rdi", "rsi", "rdx", "rcx", "r8", "r9", "rax", "rbx", "rbp", "r10", "r11", "r12", "r13", "r14", "r15" };
	for (int i = 0; i < 15; i++)
		printf("[crash] %s=%016llx%s", names[i], (unsigned long long)mc[1 + i], i % 3 == 2 ? "\n" : " ");
	printf("[crash] text at %p\n", __orbis_text_start);
	fflush(stdout);
	// The eboot is built with frame pointers. JIT code isn't, so what's on the stack is printed as well.
	uint64_t frame = rbp;
	for (int i = 0; i < 32 && frame > rsp && frame < rsp + 0x200000 && (frame & 7) == 0; i++) {
		const uint64_t *f = (const uint64_t *)frame;
		printf("[crash] frame %d: text+%llx%s\n", i, (unsigned long long)(f[1] - base), InEboot(f[1]) ? "" : " (not the eboot)");
		if (f[0] <= frame)
			break;
		frame = f[0];
	}
	const uint64_t *stack = (const uint64_t *)(rsp & ~7ULL);
	for (int i = 0, n = 0; i < 256 && n < 40; i++) {
		if (InEboot(stack[i])) {
			printf("[crash] stack+%x: text+%llx\n", i * 8, (unsigned long long)(stack[i] - base));
			n++;
		}
	}
	fflush(stdout);
	PS5_Exit(1);
}

void PS5_InstallCrashLog() {
	struct sigaction sa{};
	sa.sa_sigaction = &OnCrash;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&sa.sa_mask);
	for (int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS })
		sigaction(sig, &sa, nullptr);
	signal(SIGPIPE, SIG_IGN);
}
