// PS5SXP: runs the title's screens on a Linux PC without a window, to look at them (build.sh host, build.sh shots).
//   sxhost <assets> <width> <height> [step ...]
// Steps: wait:<frames>  key:<code>  hold:<code>:<frames>  axis:<id>:<value>  shot:<file.png>  boot:<file>  font:<...>
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "Common/GPU/GraphicsContext.h"
#include "Common/GPU/Vulkan/FrameGen/SXFrameGen.h"
#include "Common/GPU/Vulkan/VulkanContext.h"
#include "Common/GPU/Vulkan/VulkanGraphicsContext.h"
#include "Common/Input/InputState.h"
#include "Common/StringUtils.h"
#include "Common/System/Display.h"
#include "Common/System/NativeApp.h"
#include "Common/System/Request.h"
#include "Common/System/System.h"
#include "Common/Thread/ThreadUtil.h"
#include "Common/TimeUtil.h"
#include "Core/CmdLine.h"
#include "Core/Config.h"
#include "Core/EmuThread.h"
#include "Core/Screenshot.h"

static int g_width = 1920, g_height = 1080;
static std::atomic<bool> g_quit{ false };

void System_Toast(std::string_view text) { printf("[host] toast: %.*s\n", (int)text.size(), text.data()); }
void System_ShowKeyboard() {}
void System_Vibrate(int length_ms) {}
AudioBackend *System_CreateAudioBackend() { return nullptr; }
bool System_AudioRecordingIsAvailable() { return false; }
bool System_AudioRecordingState() { return false; }
void System_LaunchUrl(LaunchUrlType urlType, std::string_view url) {}
void System_AskForPermission(SystemPermission permission) {}
PermissionStatus System_GetPermissionStatus(SystemPermission permission) { return PERMISSION_STATUS_GRANTED; }
std::vector<std::string> System_GetCameraDeviceList() { return {}; }
void System_Notify(SystemNotification notification) {}
std::vector<std::string> System_GetPropertyStringVec(SystemProperty prop) { return {}; }

bool System_MakeRequest(SystemRequestType type, int requestId, const std::string &param1, const std::string &param2, int64_t param3, int64_t param4) {
	if (type == SystemRequestType::EXIT_APP) {
		g_quit = true;
		return true;
	}
	if (type == SystemRequestType::INPUT_TEXT_MODAL && getenv("SX_TEXT")) {
		g_requestManager.PostSystemSuccess(requestId, getenv("SX_TEXT"));
		return true;
	}
	return false;
}

std::string System_GetProperty(SystemProperty prop) {
	switch (prop) {
	case SYSPROP_NAME: return "Host";
	case SYSPROP_LANGREGION: return "en_US";
	default: return "";
	}
}

int64_t System_GetPropertyInt(SystemProperty prop) {
	switch (prop) {
	case SYSPROP_AUDIO_SAMPLE_RATE: return 48000;
	case SYSPROP_AUDIO_FRAMES_PER_BUFFER: return 256;
	case SYSPROP_DEVICE_TYPE: return DEVICE_TYPE_TV;
	case SYSPROP_DISPLAY_COUNT: return 1;
	case SYSPROP_DISPLAY_XRES: return g_width;
	case SYSPROP_DISPLAY_YRES: return g_height;
	default: return -1;
	}
}

float System_GetPropertyFloat(SystemProperty prop) {
	switch (prop) {
	case SYSPROP_DISPLAY_REFRESH_RATE: return 60.0f;
	case SYSPROP_DISPLAY_DPI: return 96.0f * g_height / 900.0f;  // As in PS5System.cpp
	case SYSPROP_DISPLAY_LOGICAL_DPI: return 96.0f;
	case SYSPROP_DISPLAY_SAFE_INSET_LEFT:
	case SYSPROP_DISPLAY_SAFE_INSET_RIGHT:
	case SYSPROP_DISPLAY_SAFE_INSET_TOP:
	case SYSPROP_DISPLAY_SAFE_INSET_BOTTOM: return 0.0f;
	default: return -1.0f;
	}
}

bool System_GetPropertyBool(SystemProperty prop) {
	return prop == SYSPROP_CAN_JIT || prop == SYSPROP_HAS_BACK_BUTTON;
}

struct Script {
	std::vector<std::string> steps;
	size_t at = 0;
	int wait = 0;
	int held = 0;
	std::atomic<bool> shooting{ false };

	static void Key(int code, bool down) {
		KeyInput key{};
		key.deviceId = DEVICE_ID_PAD_0;
		key.keyCode = (InputKeyCode)code;
		key.flags = down ? KeyInputFlags::DOWN : KeyInputFlags::UP;
		NativeKey(key);
	}

	// Before each frame. False at the end.
	bool Step() {
		if (shooting || (wait > 0 && wait-- > 0))
			return true;
		if (held) {
			Key(held, false);
			held = 0;
			wait = 2;
			return true;
		}
		if (at >= steps.size())
			return false;
		std::vector<std::string> p;
		SplitString(steps[at++], ':', p);
		const std::string arg = p.size() > 1 ? p[1] : "";
		if (p[0] == "wait") {
			wait = atoi(arg.c_str());
		} else if (p[0] == "key" || p[0] == "hold") {
			held = atoi(arg.c_str());
			wait = p.size() > 2 ? atoi(p[2].c_str()) : 1;
			Key(held, true);
		} else if (p[0] == "axis" && p.size() > 2) {
			AxisInput axis{};
			axis.deviceId = DEVICE_ID_PAD_0;
			axis.axisId = (InputAxis)atoi(arg.c_str());
			axis.value = (float)atof(p[2].c_str());
			NativeAxis(&axis, 1);
			wait = 2;
		} else if (p[0] == "move" && p.size() > 2) {
			printf("[host] move %s: %s\n", arg.c_str(), rename(arg.c_str(), p[2].c_str()) == 0 ? "ok" : "FAILED");
		} else if (p[0] == "boot") {
			System_PostUIMessage(UIMessage::REQUEST_GAME_BOOT, arg);
		} else if (p[0] == "shot") {
			shooting = true;
			ScheduleScreenshot(Path(arg), ScreenshotFormat::PNG, ScreenshotType::Output, -1, [this, arg](ScreenshotResult result) {
				printf("[host] %s: %s\n", arg.c_str(), result == ScreenshotResult::Success ? "ok" : "FAILED");
				shooting = false;
			});
		} else {
			printf("[host] unknown step %s\n", p[0].c_str());
		}
		return true;
	}
};

int main(int argc, char *argv[]) {
	if (argc < 4) {
		printf("sxhost <assets> <width> <height> [step ...]\n");
		return 2;
	}
	setvbuf(stdout, nullptr, _IOLBF, 0);
	g_width = atoi(argv[2]);
	g_height = atoi(argv[3]);
	Script script;
	script.steps.assign(argv + 4, argv + argc);

	TimeInit();
	SetCurrentThreadName("Main");
	CommandLineOptions options{};
	const char *args[] = { "sxhost" };
	g_display.pixel_xres = g_width;
	g_display.pixel_yres = g_height;
	NativeInit(1, args, options, "", argv[1], nullptr);
	g_Config.iGPUBackend = (int)GPUBackend::VULKAN;

	std::string error;
	VulkanGraphicsContext *graphics = new VulkanGraphicsContext();
	if (!graphics->InitAPI(nullptr, &g_Config.sVulkanDevice, &error)) {
		printf("[host] no Vulkan: %s\n", error.c_str());
		return 1;
	}
	((VulkanContext *)graphics->GetAPIContext())->SetCbGetDrawSize([]() { return VkExtent2D{ (uint32_t)g_width, (uint32_t)g_height }; });
	if (!graphics->InitSurface(WINDOWSYSTEM_DISPLAY, nullptr, nullptr, &error)) {
		printf("[host] no surface: %s\n", error.c_str());
		return 1;
	}
	if (getenv("SX_LOSSLESS"))
		SXFrameGen::SetLosslessDll(getenv("SX_LOSSLESS"));
	if (getenv("SX_HZ"))
		SXFrameGen::SetDisplayHz(atof(getenv("SX_HZ")));
	Native_UpdateScreenScale(g_width, g_height, 1.0f);
	bool ok = true;
	RunMainLoop(graphics, new NativeApplication(), [&](GraphicsContext *context) {
		NativeFrame(context);
		return script.Step() && !g_quit;
	});
	graphics->ShutdownSurface();
	graphics->ShutdownAPI();
	delete graphics;
	NativeShutdown();
	printf("[host] ended\n");
	return ok ? 0 : 1;
}
