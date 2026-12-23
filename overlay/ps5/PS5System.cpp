// PS5SXP: the System_ functions PPSSPP asks its platform for.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "ppsspp_config.h"
#include "Common/Audio/AudioBackend.h"
#include "Common/Data/Encoding/Utf8.h"
#include "Common/Log.h"
#include "Common/System/NativeApp.h"
#include "Common/System/Request.h"
#include "Common/System/System.h"
#include "ps5/PS5Title.h"

extern const char *PPSSPP_GIT_VERSION;

extern "C" {
int sceKernelSendNotificationRequest(int device, void *request, size_t size, int blocking);
int sceKernelLoadStartModule(const char *path, size_t args, const void *argp, uint32_t flags, void *opt, int *result);
int sceKernelDlsym(int handle, const char *symbol, void **addr);
int sceSystemServiceParamGetInt(int param, int *value);
int sceUserServiceGetInitialUser(int32_t *user);
int sceNetInit(void);
int sceNetPoolCreate(const char *name, int size, int flags);
int sceNetResolverCreate(const char *name, int pool, int flags);
int sceNetResolverStartNtoa(int resolver, const char *host, struct in_addr *addr, int timeout, int retries, int flags);
int sceNetResolverDestroy(int resolver);
}

static std::atomic<bool> g_quit;
static std::atomic<bool> g_restart;
static std::mutex g_tasksLock;
static std::deque<std::function<void()>> g_tasks;
static std::mutex g_clipboardLock;
static std::string g_clipboard;
static int g_width = 1920;
static int g_height = 1080;
static float g_hz = 59.94f;

bool PS5_QuitRequested() { return g_quit; }
bool PS5_RestartRequested() { return g_restart; }

void PS5_SetDisplay(int width, int height, float hz) {
	g_width = width;
	g_height = height;
	g_hz = hz;
}

// For PPSSPP's own connections (Common/Net/Resolve.cpp). The covers have the same in https/SXHttpsPS5.cpp.
bool PS5_ResolveHost(const char *host, char *address, size_t size) {
	in_addr addr{};
	if (inet_pton(AF_INET, host, &addr) != 1) {
		static const int pool = [] {
			sceNetInit();  // Fails when it's up already.
			return sceNetPoolCreate("ps5sxp-dns", 64 * 1024, 0);
		}();
		const int resolver = sceNetResolverCreate("ps5sxp-dns", pool, 0);
		const int rc = resolver < 0 ? resolver : sceNetResolverStartNtoa(resolver, host, &addr, 0, 0, 0);
		if (resolver >= 0)
			sceNetResolverDestroy(resolver);
		if (rc < 0) {
			printf("[net] can't find %s (%08x)\n", host, rc);
			return false;
		}
	}
	return inet_ntop(AF_INET, &addr, address, size) != nullptr;
}

void PS5_Notify(const std::string &text) {
	// A plain message. The text starts at byte 0x2d of the request.
	static std::mutex lock;
	static char request[0xc30];
	std::lock_guard<std::mutex> guard(lock);
	memset(request, 0, sizeof(request));
	snprintf(request + 0x2d, 1024, "%s", text.c_str());
	sceKernelSendNotificationRequest(0, request, sizeof(request), 0);
}

// The console's own keyboard. Newer system software doesn't let a title load it, then there's none.
namespace {
struct ImeParam {
	int32_t user;
	uint32_t type;
	uint64_t languages;
	uint32_t enterLabel;
	uint32_t inputMethod;
	void *filter;
	uint32_t option;
	uint32_t maxLength;
	char16_t *text;
	float x, y;
	uint32_t alignX, alignY;
	const char16_t *placeholder;
	const char16_t *title;
	int8_t reserved[16];
};
static_assert(sizeof(ImeParam) == 96, "the console's layout");
struct ImeResult {
	uint32_t end;
	int32_t reserved[16];
};

struct Keyboard {
	bool tried = false;
	int (*init)(ImeParam *, void *) = nullptr;
	int (*status)() = nullptr;
	int (*result)(ImeResult *) = nullptr;
	int (*term)() = nullptr;
	int request = -1;
	char16_t text[513];
	char16_t title[96];
};
Keyboard g_keyboard;
std::mutex g_keyboardLock;

bool KeyboardAvailable() {
	Keyboard &k = g_keyboard;
	if (k.tried)
		return k.init != nullptr;
	k.tried = true;
	int started = 0;
	const int module = sceKernelLoadStartModule("/system/common/lib/libSceImeDialog.sprx", 0, nullptr, 0, nullptr, &started);
	void *f[4]{};
	static const char *const names[4] = { "sceImeDialogInit", "sceImeDialogGetStatus", "sceImeDialogGetResult", "sceImeDialogTerm" };
	bool ok = module >= 0;
	for (int i = 0; ok && i < 4; i++)
		ok = sceKernelDlsym(module, names[i], &f[i]) == 0 && f[i];
	if (ok) {
		k.init = (decltype(k.init))f[0];
		k.status = (decltype(k.status))f[1];
		k.result = (decltype(k.result))f[2];
		k.term = (decltype(k.term))f[3];
	}
	printf("[keyboard] the console's: %s (module %08x)\n", ok ? "yes" : "no", module);
	fflush(stdout);
	return ok;
}

bool KeyboardOpen(int requestId, const std::string &title, const std::string &text, bool password) {
	std::lock_guard<std::mutex> guard(g_keyboardLock);
	Keyboard &k = g_keyboard;
	if (!KeyboardAvailable() || k.request >= 0)
		return false;
	const std::u16string wideTitle = ConvertUTF8ToUCS2(title);
	const std::u16string wideText = ConvertUTF8ToUCS2(text);
	memset(k.text, 0, sizeof(k.text));
	memset(k.title, 0, sizeof(k.title));
	std::copy_n(wideTitle.data(), std::min<size_t>(wideTitle.size(), 95), k.title);
	std::copy_n(wideText.data(), std::min<size_t>(wideText.size(), 512), k.text);
	ImeParam p{};
	sceUserServiceGetInitialUser(&p.user);
	p.option = 0x2 | (password ? 0x4 | 0x20 : 0);  // no automatic capitals. A password isn't shown or learned.
	p.type = password ? 1 : 0;
	p.maxLength = 512;
	p.text = k.text;
	p.x = 960.0f;
	p.y = 300.0f;
	p.alignX = p.alignY = 1;
	p.title = k.title;
	if (k.init(&p, nullptr) < 0)
		return false;
	k.request = requestId;
	return true;
}

void KeyboardPoll() {
	std::lock_guard<std::mutex> guard(g_keyboardLock);
	Keyboard &k = g_keyboard;
	if (k.request < 0)
		return;
	const int status = k.status();
	if (status == 1)
		return;
	ImeResult r{};
	const bool ok = status == 2 && k.result(&r) == 0 && r.end == 0;
	k.term();
	const int request = k.request;
	k.request = -1;
	if (ok)
		g_requestManager.PostSystemSuccess(request, ConvertUCS2ToUTF8(k.text));
	else
		g_requestManager.PostSystemFailure(request);
	memset(k.text, 0, sizeof(k.text));  // it may have been a password
}
}  // namespace

// For the title's first thread, which the console's dialogs belong to. PPSSPP calls the thread that draws the main one.
static void RunOnFirstThread(std::function<void()> func) {
	std::lock_guard<std::mutex> guard(g_tasksLock);
	g_tasks.push_back(std::move(func));
}

void PS5_RunMainThreadTasks() {
	for (;;) {
		std::function<void()> task;
		{
			std::lock_guard<std::mutex> guard(g_tasksLock);
			if (g_tasks.empty())
				break;
			task = std::move(g_tasks.front());
			g_tasks.pop_front();
		}
		task();
	}
	KeyboardPoll();
}

void System_Toast(std::string_view text) {
	PS5_Notify(std::string(text));
}

void System_ShowKeyboard() {}

void System_Vibrate(int length_ms) {
	PS5_PadRumble(length_ms);
}

AudioBackend *System_CreateAudioBackend() {
	return nullptr;  // PS5Audio.cpp calls NativeMix
}

bool System_AudioRecordingIsAvailable() { return false; }
bool System_AudioRecordingState() { return false; }

void System_LaunchUrl(LaunchUrlType urlType, std::string_view url) {
	INFO_LOG(Log::System, "Not opened: %.*s", (int)url.size(), url.data());
}

void System_AskForPermission(SystemPermission permission) {}
PermissionStatus System_GetPermissionStatus(SystemPermission permission) { return PERMISSION_STATUS_GRANTED; }
std::vector<std::string> System_GetCameraDeviceList() { return {}; }

bool System_MakeRequest(SystemRequestType type, int requestId, const std::string &param1, const std::string &param2, int64_t param3, int64_t param4) {
	switch (type) {
	case SystemRequestType::SET_WINDOW_TITLE:
		// The report's game (installer/src/report.c).
		if (!param1.empty())
			printf("[game] start: %s\n", param1.c_str());
		return true;
	case SystemRequestType::EXIT_APP:
		g_quit = true;
		return true;
	case SystemRequestType::RESTART_APP:
		g_restart = true;
		return true;
	case SystemRequestType::COPY_TO_CLIPBOARD: {
		std::lock_guard<std::mutex> guard(g_clipboardLock);
		g_clipboard = param1;
		return true;
	}
	case SystemRequestType::INPUT_TEXT_MODAL: {
		// param3: whether it's a password. The keyboard belongs to the first thread.
		RunOnFirstThread([=]() {
			if (!KeyboardOpen(requestId, param1, param2, param3 != 0))
				g_requestManager.PostSystemFailure(requestId);
		});
		return true;
	}
	default:
		return false;
	}
}

static std::string SystemLanguage() {
	static const char *const languages[] = {
		"ja_JP", "en_US", "fr_FR", "es_ES", "de_DE", "it_IT", "nl_NL", "pt_PT", "ru_RU", "ko_KR",
		"zh_TW", "zh_CN", "fi_FI", "sv_SE", "da_DK", "no_NO", "pl_PL", "pt_BR", "en_GB", "tr_TR",
		"es_LA", "ar_AE", "fr_FR", "cz_CZ", "hu_HU", "gr_EL", "ro_RO", "th_TH", "vi_VN", "id_ID", "uk_UA",
	};
	int value = 1;
	if (sceSystemServiceParamGetInt(1, &value) != 0 || value < 0 || value >= (int)ARRAY_SIZE(languages))
		value = 1;
	return languages[value];
}

std::string System_GetProperty(SystemProperty prop) {
	switch (prop) {
	case SYSPROP_NAME:
		return "PlayStation 5";
	case SYSPROP_DEVICE_MODEL:
		return "PlayStation 5";
	case SYSPROP_LANGREGION:
		return SystemLanguage();
	case SYSPROP_CLIPBOARD_TEXT: {
		std::lock_guard<std::mutex> guard(g_clipboardLock);
		return g_clipboard;
	}
	case SYSPROP_BUILD_VERSION:
		return PPSSPP_GIT_VERSION;
	case SYSPROP_USER_DOCUMENTS_DIR:
		return "/data/PS5SXP";
	default:
		return "";
	}
}

std::vector<std::string> System_GetPropertyStringVec(SystemProperty prop) {
	if (prop == SYSPROP_TEMP_DIRS) {
		if (const char *tmp = getenv("TMPDIR"))
			return { tmp };
	}
	return {};
}

int64_t System_GetPropertyInt(SystemProperty prop) {
	switch (prop) {
	case SYSPROP_AUDIO_SAMPLE_RATE:
		return 48000;
	case SYSPROP_AUDIO_FRAMES_PER_BUFFER:
		return 256;
	case SYSPROP_DEVICE_TYPE:
		return DEVICE_TYPE_TV;
	case SYSPROP_DISPLAY_COUNT:
		return 1;
	case SYSPROP_DISPLAY_XRES:
		return g_width;
	case SYSPROP_DISPLAY_YRES:
		return g_height;
	case SYSPROP_KEYBOARD_LAYOUT:
		return KEYBOARD_LAYOUT_QWERTY;
	default:
		return -1;
	}
}

float System_GetPropertyFloat(SystemProperty prop) {
	switch (prop) {
	case SYSPROP_DISPLAY_REFRESH_RATE:
		return g_hz;
	case SYSPROP_DISPLAY_DPI:
		// The screen is 900 units high, whatever its pixels.
		return 96.0f * g_height / 900.0f;
	case SYSPROP_DISPLAY_LOGICAL_DPI:
		return 96.0f;
	case SYSPROP_DISPLAY_SAFE_INSET_LEFT:
	case SYSPROP_DISPLAY_SAFE_INSET_RIGHT:
	case SYSPROP_DISPLAY_SAFE_INSET_TOP:
	case SYSPROP_DISPLAY_SAFE_INSET_BOTTOM:
		return 0.0f;
	default:
		return -1.0f;
	}
}

bool System_GetPropertyBool(SystemProperty prop) {
	switch (prop) {
	case SYSPROP_CAN_JIT:
	case SYSPROP_HAS_BACK_BUTTON:
	case SYSPROP_CAN_GET_FREE_SPACE_FAST:
	case SYSPROP_ENOUGH_RAM_FOR_FULL_ISO:
		return true;
	case SYSPROP_HAS_TEXT_INPUT_DIALOG: {
		std::lock_guard<std::mutex> guard(g_keyboardLock);
		return KeyboardAvailable();
	}
	default:
		return false;
	}
}

void System_Notify(SystemNotification notification) {
	if (notification == SystemNotification::AUDIO_RESET_DEVICE) {
		PS5_AudioStop();
		PS5_AudioStart();
	}
}
