// PS5SXP: the DualSense. A thread reads it and hands PPSSPP the changes, with the key codes and axes its SDL
// port uses, so its default mapping fits.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <unistd.h>

#include "Common/Input/InputState.h"
#include "Common/Input/KeyCodes.h"
#include "Common/System/NativeApp.h"
#include "Common/Thread/ThreadUtil.h"
#include "Common/TimeUtil.h"
#include "Core/KeyMap.h"
#include "ps5/PS5Title.h"

struct PadData {
	uint32_t buttons;
	uint8_t lx, ly, rx, ry;
	uint8_t l2, r2;
	uint8_t pad[2];
	uint8_t rest[244];

	bool Connected() const { return rest[76 - 12] != 0; }
	int Touches() const { return rest[40]; }
	int TouchX() const {
		uint16_t x;
		memcpy(&x, &rest[48], sizeof(x));
		return x;
	}
};
static_assert(offsetof(PadData, rest) == 12, "the console's layout");

struct PadVibration {
	uint8_t large;
	uint8_t small;
};

extern "C" {
int sceUserServiceInitialize(const void *params);
int sceUserServiceGetInitialUser(int32_t *user);
int scePadInit(void);
int scePadOpen(int32_t user, int32_t type, int32_t index, const void *param);
int scePadGetHandle(int32_t user, int32_t type, int32_t index);
int scePadReadState(int32_t handle, PadData *data);
int scePadSetVibration(int32_t handle, const PadVibration *param);
int scePadSetVibrationMode(int32_t handle, int mode);
}

enum : uint32_t {
	PAD_L3 = 0x2, PAD_R3 = 0x4, PAD_OPTIONS = 0x8,
	PAD_UP = 0x10, PAD_RIGHT = 0x20, PAD_DOWN = 0x40, PAD_LEFT = 0x80,
	PAD_L2 = 0x100, PAD_R2 = 0x200, PAD_L1 = 0x400, PAD_R1 = 0x800,
	PAD_TRIANGLE = 0x1000, PAD_CIRCLE = 0x2000, PAD_CROSS = 0x4000, PAD_SQUARE = 0x8000,
	PAD_TOUCHPAD = 0x100000,
	// Ours: which half of the touchpad was pressed.
	PAD_TOUCH_RIGHT = 0x40000000,
};

static const struct {
	uint32_t mask;
	InputKeyCode code;
} g_buttons[] = {
	{ PAD_UP, NKCODE_DPAD_UP },
	{ PAD_DOWN, NKCODE_DPAD_DOWN },
	{ PAD_LEFT, NKCODE_DPAD_LEFT },
	{ PAD_RIGHT, NKCODE_DPAD_RIGHT },
	{ PAD_CROSS, NKCODE_BUTTON_2 },
	{ PAD_CIRCLE, NKCODE_BUTTON_3 },
	{ PAD_SQUARE, NKCODE_BUTTON_4 },
	{ PAD_TRIANGLE, NKCODE_BUTTON_1 },
	{ PAD_R1, NKCODE_BUTTON_5 },
	{ PAD_L1, NKCODE_BUTTON_6 },
	{ PAD_OPTIONS, NKCODE_BUTTON_10 },
	{ PAD_L3, NKCODE_BUTTON_THUMBL },
	{ PAD_R3, NKCODE_BUTTON_THUMBR },
	{ PAD_TOUCHPAD, NKCODE_BUTTON_9 },    // the left half: Select
	{ PAD_TOUCH_RIGHT, NKCODE_BACK },     // the right half: the pause menu
};

static std::atomic<bool> g_run;
static std::atomic<int> g_handle{ -1 };
static std::atomic<double> g_rumbleEnd;
static std::thread g_thread;

static void SendAxis(InputAxis axis, float value, float *last) {
	if (value == *last)
		return;
	*last = value;
	AxisInput input{};
	input.deviceId = DEVICE_ID_PAD_0;
	input.axisId = axis;
	input.value = value;
	NativeAxis(&input, 1);
}

static float Stick(uint8_t v) {
	return std::clamp(((int)v - 128) / 127.0f, -1.0f, 1.0f);
}

static void PadThread() {
	SetCurrentThreadName("Pad");
	int32_t user = -1;
	sceUserServiceInitialize(nullptr);
	const int rcUser = sceUserServiceGetInitialUser(&user);
	const int rcInit = scePadInit();
	int handle = scePadOpen(user, 0, 0, nullptr);
	if (handle < 0)
		handle = scePadGetHandle(user, 0, 0);
	printf("[pad] user %d (%08x), init %08x, handle %d\n", user, rcUser, rcInit, handle);
	fflush(stdout);
	if (handle < 0)
		return;
	scePadSetVibrationMode(handle, 2);  // both motors by strength, as a DualShock 4's
	g_handle = handle;
	KeyMap::NotifyPadConnected(DEVICE_ID_PAD_0, "DualSense");

	uint32_t last = 0;
	float axes[6]{};
	while (g_run) {
		PadData data{};
		const int rc = scePadReadState(handle, &data);
		if (rc != 0 || !data.Connected()) {
			// Nothing stays pressed on a controller that's gone.
			data = PadData{};
			data.lx = data.ly = data.rx = data.ry = 128;
		}
		uint32_t buttons = data.buttons;
		if (buttons & PAD_TOUCHPAD) {
			// The half counts from the press on, wherever the finger goes.
			const bool wasRight = (last & PAD_TOUCH_RIGHT) != 0;
			const bool wasLeft = (last & PAD_TOUCHPAD) != 0;
			const bool right = wasRight || (!wasLeft && data.Touches() > 0 && data.TouchX() >= 960);
			if (right)
				buttons = (buttons & ~PAD_TOUCHPAD) | PAD_TOUCH_RIGHT;
		}
		const uint32_t changed = buttons ^ last;
		for (const auto &b : g_buttons) {
			if (changed & b.mask)
				NativeKey(KeyInput(DEVICE_ID_PAD_0, b.code, (buttons & b.mask) ? KeyInputFlags::DOWN : KeyInputFlags::UP));
		}
		last = buttons;
		SendAxis(JOYSTICK_AXIS_X, Stick(data.lx), &axes[0]);
		SendAxis(JOYSTICK_AXIS_Y, Stick(data.ly), &axes[1]);
		SendAxis(JOYSTICK_AXIS_Z, Stick(data.rx), &axes[2]);
		SendAxis(JOYSTICK_AXIS_RZ, Stick(data.ry), &axes[3]);
		SendAxis(JOYSTICK_AXIS_LTRIGGER, data.l2 / 255.0f, &axes[4]);
		SendAxis(JOYSTICK_AXIS_RTRIGGER, data.r2 / 255.0f, &axes[5]);

		const double end = g_rumbleEnd;
		if (end != 0.0 && time_now_d() >= end) {
			g_rumbleEnd = 0.0;
			const PadVibration off{};
			scePadSetVibration(handle, &off);
		}
		usleep(2000);
	}
	const PadVibration off{};
	scePadSetVibration(handle, &off);
}

void PS5_PadStart() {
	g_run = true;
	g_thread = std::thread(&PadThread);
}

void PS5_PadStop() {
	g_run = false;
	if (g_thread.joinable())
		g_thread.join();
}

void PS5_PadRumble(int ms) {
	const int handle = g_handle;
	if (handle < 0)
		return;
	// The negative ones are touch feedback, which a controller doesn't need.
	if (ms <= 0)
		return;
	const PadVibration on{ 96, 160 };
	scePadSetVibration(handle, &on);
	g_rumbleEnd = time_now_d() + std::min(ms, 2000) / 1000.0;
}
