// PS5SXP: the console kernel's memory calls, as MemArenaPS5.cpp and MemoryUtilPS5.cpp use them.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {
int sceKernelAllocateDirectMemory(int64_t searchStart, int64_t searchEnd, size_t len, size_t alignment, int memoryType, int64_t *physOut);
int sceKernelReleaseDirectMemory(int64_t start, size_t len);
int64_t sceKernelGetDirectMemorySize(void);
int sceKernelMapDirectMemory(void **addr, size_t len, int prot, int flags, int64_t phys, size_t alignment);
int sceKernelReserveVirtualRange(void **addr, size_t len, int flags, size_t alignment);
int sceKernelMunmap(void *addr, size_t len);
int sceKernelMprotect(const void *addr, size_t len, int prot);
int sceKernelJitCreateSharedMemory(int flags, size_t len, int maxProt, int *handle);
int sceKernelJitMapSharedMemory(int handle, int prot, void **addr);
}

namespace PS5Mem {
constexpr size_t PAGE = 0x4000;
constexpr int MAP_FIXED_FLAG = 0x10;
constexpr int PROT_RW = 0x03;    // CPU read and write
constexpr int PROT_RWX = 0x07;
constexpr int TYPE_CACHED = 12;  // the type PS5SX2's guest memory and RADV's heap use

inline size_t RoundUp(size_t x) { return (x + PAGE - 1) & ~(PAGE - 1); }

// Allocates direct memory, returns its physical offset or -1.
inline int64_t AllocPhys(size_t size, size_t alignment = PAGE) {
	int64_t phys = -1;
	const int rc = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), size, alignment, TYPE_CACHED, &phys);
	return rc == 0 ? phys : -1;
}
}  // namespace PS5Mem
