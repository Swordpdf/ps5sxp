// PS5SXP: memory pages. Code goes to JIT shared memory (which only an elevated title gets), the rest to
// direct memory. mmap() isn't used: a title's sandbox refuses it, and flexible memory is scarce.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-2.0-or-later

#include "ppsspp_config.h"

#if PPSSPP_PLATFORM(PS5)

#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <unistd.h>

#include "Common/CommonTypes.h"
#include "Common/Log.h"
#include "Common/MemoryUtil.h"
#include "Common/PS5Memory.h"

using namespace PS5Mem;

namespace {
struct Block {
	size_t size;
	int64_t phys;  // -1: none
	int jitHandle;  // -1: none
	bool reservation;
};
struct Committed {
	size_t size;
	int64_t phys;
};
std::mutex g_lock;
std::map<uintptr_t, Block> g_blocks;
std::map<uintptr_t, Committed> g_committed;

int ToProt(uint32_t flags) {
	int prot = 0;
	if (flags & MEM_PROT_READ)
		prot |= 1;
	if (flags & MEM_PROT_WRITE)
		prot |= 3;
	if (flags & MEM_PROT_EXEC)
		prot |= 4;
	return prot;
}

void *MapNew(size_t size, int prot, int64_t *physOut) {
	const int64_t phys = AllocPhys(size);
	if (phys < 0)
		return nullptr;
	void *addr = nullptr;
	if (sceKernelMapDirectMemory(&addr, size, prot, 0, phys, PAGE) != 0) {
		sceKernelReleaseDirectMemory(phys, size);
		return nullptr;
	}
	*physOut = phys;
	return addr;
}
}  // namespace

void *AllocateExecutableMemory(size_t size) {
	size = RoundUp(size);
	int handle = -1;
	void *addr = nullptr;
	const int created = sceKernelJitCreateSharedMemory(0, size, PROT_RWX, &handle);
	const int mapped = created == 0 ? sceKernelJitMapSharedMemory(handle, PROT_RWX, &addr) : -1;
	std::lock_guard<std::mutex> guard(g_lock);
	if (mapped == 0 && addr) {
		g_blocks[(uintptr_t)addr] = { size, -1, handle, false };
		INFO_LOG(Log::JIT, "Code memory: %d KB at %p", (int)(size >> 10), addr);
		return addr;
	}
	if (created == 0)
		close(handle);

	// Some systems let an elevated title make its direct memory executable instead.
	int64_t phys = -1;
	addr = MapNew(size, PROT_RW, &phys);
	if (addr && sceKernelMprotect(addr, size, PROT_RWX) == 0) {
		g_blocks[(uintptr_t)addr] = { size, phys, -1, false };
		INFO_LOG(Log::JIT, "Code memory: %d KB of direct memory at %p (JIT memory: %08x, %08x)", (int)(size >> 10), addr, created, mapped);
		return addr;
	}
	if (addr) {
		sceKernelMunmap(addr, size);
		sceKernelReleaseDirectMemory(phys, size);
	}
	ERROR_LOG(Log::MemMap, "No executable memory (%d bytes; JIT memory: %08x, %08x). Is the title elevated?", (int)size, created, mapped);
	return nullptr;
}

void *AllocateMemoryPages(size_t size, uint32_t memProtFlags) {
	size = RoundUp(size);
	if (memProtFlags & MEM_PROT_EXEC)
		return AllocateExecutableMemory(size);
	int64_t phys = -1;
	void *addr = MapNew(size, ToProt(memProtFlags), &phys);
	if (!addr) {
		ERROR_LOG(Log::MemMap, "Failed to allocate %d bytes of memory pages", (int)size);
		return nullptr;
	}
	std::lock_guard<std::mutex> guard(g_lock);
	g_blocks[(uintptr_t)addr] = { size, phys, -1, false };
	return addr;
}

void *ReserveMemoryPages(size_t size) {
	size = RoundUp(size);
	void *addr = nullptr;
	const int rc = sceKernelReserveVirtualRange(&addr, size, 0, 0);
	if (rc != 0) {
		ERROR_LOG(Log::MemMap, "Failed to reserve %lld bytes of address space: %08x", (long long)size, rc);
		return nullptr;
	}
	std::lock_guard<std::mutex> guard(g_lock);
	g_blocks[(uintptr_t)addr] = { size, -1, -1, true };
	return addr;
}

bool CommitMemoryPages(void *ptr, size_t size) {
	const uintptr_t start = (uintptr_t)ptr & ~(uintptr_t)(PAGE - 1);
	const uintptr_t end = RoundUp((uintptr_t)ptr + size);
	std::lock_guard<std::mutex> guard(g_lock);
	// Ranges can overlap what's committed already, whose contents have to stay.
	uintptr_t pos = start;
	while (pos < end) {
		auto next = g_committed.upper_bound(pos);
		if (next != g_committed.begin()) {
			auto prev = std::prev(next);
			if (prev->first + prev->second.size > pos) {
				pos = prev->first + prev->second.size;
				continue;
			}
		}
		const uintptr_t stop = next != g_committed.end() && next->first < end ? next->first : end;
		const int64_t phys = AllocPhys(stop - pos);
		void *addr = (void *)pos;
		const int rc = phys < 0 ? -1 : sceKernelMapDirectMemory(&addr, stop - pos, PROT_RW, MAP_FIXED_FLAG, phys, PAGE);
		if (rc != 0) {
			if (phys >= 0)
				sceKernelReleaseDirectMemory(phys, stop - pos);
			ERROR_LOG(Log::MemMap, "CommitMemoryPages failed (%p, %lld bytes): %08x", (void *)pos, (long long)(stop - pos), rc);
			return false;
		}
		memset(addr, 0, stop - pos);
		g_committed[pos] = { stop - pos, phys };
		pos = stop;
	}
	return true;
}

void *AllocateAlignedMemory(size_t size, size_t alignment) {
	void *ptr = nullptr;
	return posix_memalign(&ptr, alignment, size) == 0 ? ptr : nullptr;
}

void FreeAlignedMemory(void *ptr) {
	free(ptr);
}

void FreeMemoryPages(void *ptr, size_t size) {
	if (!ptr)
		return;
	std::lock_guard<std::mutex> guard(g_lock);
	auto it = g_blocks.find((uintptr_t)ptr);
	if (it == g_blocks.end()) {
		ERROR_LOG(Log::MemMap, "FreeMemoryPages: %p isn't an allocation", ptr);
		return;
	}
	const Block block = it->second;
	g_blocks.erase(it);
	sceKernelMunmap(ptr, block.size);
	if (block.phys >= 0)
		sceKernelReleaseDirectMemory(block.phys, block.size);
	if (block.jitHandle >= 0)
		close(block.jitHandle);
	if (block.reservation) {
		const uintptr_t start = (uintptr_t)ptr;
		for (auto c = g_committed.lower_bound(start); c != g_committed.end() && c->first < start + block.size; c = g_committed.erase(c))
			sceKernelReleaseDirectMemory(c->second.phys, c->second.size);
	}
}

void FreeExecutableMemory(void *ptr, size_t size) {
	FreeMemoryPages(ptr, size);
}

bool PlatformIsWXExclusive() {
	return false;
}

bool ProtectMemoryPages(const void *ptr, size_t size, uint32_t memProtFlags) {
	if (size == 0)
		return true;
	const uintptr_t start = (uintptr_t)ptr & ~(uintptr_t)(PAGE - 1);
	const uintptr_t end = RoundUp((uintptr_t)ptr + size);
	const int rc = sceKernelMprotect((void *)start, end - start, ToProt(memProtFlags));
	if (rc != 0) {
		ERROR_LOG(Log::MemMap, "mprotect failed (%p, %d bytes): %08x", (void *)start, (int)(end - start), rc);
		return false;
	}
	return true;
}

int GetMemoryProtectPageSize() {
	return (int)PAGE;
}

#endif  // PPSSPP_PLATFORM(PS5)
