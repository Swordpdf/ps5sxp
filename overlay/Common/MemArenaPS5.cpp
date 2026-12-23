// PS5SXP: the guest's memory. One block of direct memory, mapped at each of its mirrors' addresses.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-2.0-or-later

#include "ppsspp_config.h"

#if PPSSPP_PLATFORM(PS5)

#include <cstring>

#include "Common/Log.h"
#include "Common/MemArena.h"
#include "Common/PS5Memory.h"

using namespace PS5Mem;

size_t MemArena::roundup(size_t x) {
	return RoundUp(x);
}

bool MemArena::NeedsProbing() {
	return false;
}

bool MemArena::GrabMemSpace(size_t size) {
	size = RoundUp(size);
	phys_ = AllocPhys(size);
	if (phys_ < 0) {
		ERROR_LOG(Log::MemMap, "No %d bytes of direct memory for the guest", (int)size);
		return false;
	}
	physSize_ = size;

	// The memory may hold what an earlier user left. A shared memory file, as elsewhere, starts zeroed.
	void *view = nullptr;
	const int rc = sceKernelMapDirectMemory(&view, size, PROT_RW, 0, phys_, PAGE);
	if (rc != 0) {
		ERROR_LOG(Log::MemMap, "Mapping the guest's memory failed: %08x", rc);
		sceKernelReleaseDirectMemory(phys_, physSize_);
		phys_ = -1;
		return false;
	}
	memset(view, 0, size);
	sceKernelMunmap(view, size);
	return true;
}

void MemArena::ReleaseSpace() {
	if (reserved_mem) {
		sceKernelMunmap(reserved_mem, reserved_size);
		reserved_mem = nullptr;
		reserved_size = 0;
	}
	if (phys_ >= 0) {
		sceKernelReleaseDirectMemory(phys_, physSize_);
		phys_ = -1;
		physSize_ = 0;
	}
}

void *MemArena::CreateView(s64 offset, size_t size, void *base) {
	void *addr = base;
	const int rc = sceKernelMapDirectMemory(&addr, RoundUp(size), PROT_RW, base ? MAP_FIXED_FLAG : 0, phys_ + offset, PAGE);
	if (rc != 0) {
		NOTICE_LOG(Log::MemMap, "Mapping a view (%p, %08x bytes from %08x) failed: %08x", base, (int)size, (int)offset, rc);
		return nullptr;
	}
	if (base && addr != base) {
		NOTICE_LOG(Log::MemMap, "A view meant for %p went to %p", base, addr);
		sceKernelMunmap(addr, RoundUp(size));
		return nullptr;
	}
	return addr;
}

void MemArena::ReleaseView(s64 offset, void *view, size_t size) {
	size = RoundUp(size);
	sceKernelMunmap(view, size);
	const uintptr_t start = (uintptr_t)view;
	if (reserved_mem && start >= (uintptr_t)reserved_mem && start + size <= (uintptr_t)reserved_mem + reserved_size) {
		// Keep the range ours until ReleaseSpace, so nothing else is mapped between the views.
		void *addr = view;
		sceKernelReserveVirtualRange(&addr, size, MAP_FIXED_FLAG, 0);
	}
}

u8 *MemArena::Find4GBBase() {
	constexpr size_t FOUR_GIGS = 0x100000000ULL;
	if (reserved_mem) {
		sceKernelMunmap(reserved_mem, reserved_size);
		reserved_mem = nullptr;
		reserved_size = 0;
	}
	// The JITs want a base aligned to 4 GB. If the kernel won't align that far, reserve twice as much and pick.
	void *addr = nullptr;
	size_t size = FOUR_GIGS;
	int rc = sceKernelReserveVirtualRange(&addr, size, 0, FOUR_GIGS);
	if (rc != 0 || ((uintptr_t)addr & (FOUR_GIGS - 1)) != 0) {
		if (rc == 0)
			sceKernelMunmap(addr, size);
		addr = nullptr;
		size = 2 * FOUR_GIGS;
		rc = sceKernelReserveVirtualRange(&addr, size, 0, 0);
		if (rc != 0) {
			ERROR_LOG(Log::MemMap, "Reserving the guest's address space failed: %08x", rc);
			return nullptr;
		}
	}
	reserved_mem = addr;
	reserved_size = size;
	u8 *base = (u8 *)(((uintptr_t)addr + FOUR_GIGS - 1) & ~(uintptr_t)(FOUR_GIGS - 1));
	INFO_LOG(Log::MemMap, "Guest address space at %p (reserved %p, %d GB)", base, addr, (int)(size >> 30));
	return base;
}

#endif  // PPSSPP_PLATFORM(PS5)
