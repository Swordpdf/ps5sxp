// PS5SXP: C library functions no module gives a title.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <sys/types.h>

extern "C" void swab(const void *from, void *to, ssize_t size) {
	const uint8_t *src = (const uint8_t *)from;
	uint8_t *dst = (uint8_t *)to;
	for (; size >= 2; size -= 2, src += 2, dst += 2) {
		const uint8_t first = src[0];
		dst[0] = src[1];
		dst[1] = first;
	}
}
