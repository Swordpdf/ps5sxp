// PS5SXP: sound, through libSceAudioOut: 48 kHz float stereo in grains of 256 frames, on a thread of its own.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <unistd.h>

#include "Common/System/NativeApp.h"
#include "Common/Thread/ThreadUtil.h"
#include "ps5/PS5Title.h"

extern "C" {
int sceAudioOutInit(void);
int sceAudioOutOpen(int user, int type, int index, unsigned int frames, unsigned int rate, unsigned int format);
int sceAudioOutOutput(int handle, const void *samples);
int sceAudioOutClose(int handle);
}

static constexpr int GRAIN = 256;
static constexpr int RATE = 48000;

static std::atomic<bool> g_run;
static std::thread g_thread;

static void AudioThread() {
	SetCurrentThreadName("AudioOut");
	const int rcInit = sceAudioOutInit();
	const int handle = sceAudioOutOpen(255, 0, 0, GRAIN, RATE, 4);  // the system's user, the main port, float stereo
	printf("[audio] init %08x, port %08x\n", rcInit, handle);
	fflush(stdout);
	if (handle < 0)
		return;
	short mixed[GRAIN * 2];
	float out[2][GRAIN * 2];
	int index = 0;
	while (g_run) {
		NativeMix(mixed, GRAIN, RATE, nullptr);
		for (int i = 0; i < GRAIN * 2; i++)
			out[index][i] = mixed[i] * (1.0f / 32768.0f);
		// Waits for the grain before to be taken, which paces this loop.
		if (sceAudioOutOutput(handle, out[index]) < 0)
			usleep(GRAIN * 1000000 / RATE);
		index ^= 1;
	}
	sceAudioOutOutput(handle, nullptr);
	sceAudioOutClose(handle);
}

void PS5_AudioStart() {
	if (g_run.exchange(true))
		return;
	g_thread = std::thread(&AudioThread);
}

void PS5_AudioStop() {
	g_run = false;
	if (g_thread.joinable())
		g_thread.join();
}
